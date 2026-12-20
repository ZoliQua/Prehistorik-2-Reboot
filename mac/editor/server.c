/*
 * The level editor's local web server (macOS app): serves the editor page and the player's
 * game files from the data folder, and writes the edited levels (LEVELx.EDT) back into it.
 * It listens on 127.0.0.1 only; writing needs the token of the editor window's URL.
 */

#include <arpa/inet.h>
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>
#include "server.h"

static char _editor_dir[1024];
static char _data_dir[1024];
static char _token[64];
static int _listen_fd = -1;

enum { MAX_HEADER = 16384, MAX_BODY = 4 << 20 };

/* a plain file name: letters, digits, '_', '-', '.', not starting with '.' */
static int safe_name(const char *name) {
	if (!name[0] || name[0] == '.' || strlen(name) > 64) {
		return 0;
	}
	for (const char *p = name; *p; ++p) {
		if (!isalnum((unsigned char)*p) && *p != '_' && *p != '-' && *p != '.') {
			return 0;
		}
	}
	return 1;
}

/* the only files the editor writes: LEVEL1.EDT .. LEVELG.EDT */
static int edited_level_name(const char *name) {
	return strlen(name) == 10 && strncasecmp(name, "LEVEL", 5) == 0 && strcasecmp(name + 6, ".EDT") == 0 &&
		((name[5] >= '1' && name[5] <= '9') || (toupper((unsigned char)name[5]) >= 'A' && toupper((unsigned char)name[5]) <= 'G'));
}

static void send_all(int fd, const void *buf, size_t len) {
	const char *p = (const char *)buf;
	while (len > 0) {
		const ssize_t n = send(fd, p, len, 0);
		if (n <= 0) {
			if (n < 0 && errno == EINTR) {
				continue;
			}
			return;
		}
		p += n;
		len -= n;
	}
}

static void respond(int fd, int code, const char *status, const char *type, const void *body, size_t len) {
	char header[512];
	const int n = snprintf(header, sizeof(header),
		"HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %zu\r\nCache-Control: no-store\r\nConnection: close\r\n\r\n",
		code, status, type, len);
	send_all(fd, header, n);
	if (len) {
		send_all(fd, body, len);
	}
}

static void respond_text(int fd, int code, const char *status) {
	respond(fd, code, status, "text/plain; charset=utf-8", status, strlen(status));
}

static const char *mime_type(const char *name) {
	const char *ext = strrchr(name, '.');
	if (!ext) return "application/octet-stream";
	if (!strcasecmp(ext, ".html")) return "text/html; charset=utf-8";
	if (!strcasecmp(ext, ".js")) return "text/javascript; charset=utf-8";
	if (!strcasecmp(ext, ".css")) return "text/css; charset=utf-8";
	if (!strcasecmp(ext, ".wasm")) return "application/wasm";
	if (!strcasecmp(ext, ".png")) return "image/png";
	return "application/octet-stream";
}

static void send_file(int fd, const char *dir, const char *name) {
	char path[2048];
	snprintf(path, sizeof(path), "%s/%s", dir, name);
	FILE *fp = fopen(path, "rb");
	if (!fp) {
		respond_text(fd, 404, "Not Found");
		return;
	}
	fseek(fp, 0, SEEK_END);
	const long size = ftell(fp);
	fseek(fp, 0, SEEK_SET);
	char *buf = (size > 0) ? (char *)malloc(size) : 0;
	if (size > 0 && (!buf || fread(buf, 1, size, fp) != (size_t)size)) {
		free(buf);
		fclose(fp);
		respond_text(fd, 500, "Read Error");
		return;
	}
	fclose(fp);
	respond(fd, 200, "OK", mime_type(name), buf, size > 0 ? size : 0);
	free(buf);
}

static void send_file_list(int fd) {
	DIR *d = opendir(_data_dir);
	if (!d) {
		respond_text(fd, 500, "No Data Folder");
		return;
	}
	size_t cap = 4096, len = 0;
	char *json = (char *)malloc(cap);
	json[len++] = '[';
	struct dirent *de;
	while ((de = readdir(d))) {
		if (!safe_name(de->d_name)) {
			continue;
		}
		if (len + strlen(de->d_name) + 8 > cap) {
			cap *= 2;
			json = (char *)realloc(json, cap);
		}
		len += snprintf(json + len, cap - len, "%s\"%s\"", (len > 1) ? "," : "", de->d_name);
	}
	closedir(d);
	json[len++] = ']';
	respond(fd, 200, "OK", "application/json", json, len);
	free(json);
}

static void handle(int fd) {
	char *req = (char *)malloc(MAX_HEADER + 1);
	size_t len = 0;
	char *end = 0;
	while (!end && len < MAX_HEADER) {
		const ssize_t n = recv(fd, req + len, MAX_HEADER - len, 0);
		if (n <= 0) {
			free(req);
			return;
		}
		len += n;
		req[len] = 0;
		end = strstr(req, "\r\n\r\n");
	}
	if (!end) {
		respond_text(fd, 431, "Header Too Large");
		free(req);
		return;
	}
	*end = 0;
	char *body = end + 4;
	size_t body_len = len - (body - req);
	char method[8] = { 0 }, target[1024] = { 0 };
	if (sscanf(req, "%7s %1023s", method, target) != 2) {
		respond_text(fd, 400, "Bad Request");
		free(req);
		return;
	}
	long content_length = 0;
	char token[64] = { 0 };
	for (char *line = strstr(req, "\r\n"); line; line = strstr(line + 2, "\r\n")) {
		char *h = line + 2;
		if (!strncasecmp(h, "Content-Length:", 15)) {
			content_length = strtol(h + 15, 0, 10);
		} else if (!strncasecmp(h, "X-Pre2-Token:", 13)) {
			sscanf(h + 13, " %63[^\r\n]", token);
		}
	}
	char *query = strchr(target, '?');
	if (query) {
		*query = 0;
	}
	const char *path = target;
	if (!strcmp(method, "GET")) {
		if (!strcmp(path, "/")) {
			send_file(fd, _editor_dir, "index.html");
		} else if (!strcmp(path, "/api/files")) {
			send_file_list(fd);
		} else if (!strncmp(path, "/data/", 6) && safe_name(path + 6)) {
			send_file(fd, _data_dir, path + 6);
		} else if (path[0] == '/' && safe_name(path + 1)) {
			send_file(fd, _editor_dir, path + 1);
		} else {
			respond_text(fd, 404, "Not Found");
		}
	} else if (!strcmp(method, "PUT") || !strcmp(method, "DELETE")) {
		const char *name = !strncmp(path, "/data/", 6) ? path + 6 : "";
		if (strcmp(token, _token) != 0) {
			respond_text(fd, 403, "Forbidden");
		} else if (!edited_level_name(name)) {
			respond_text(fd, 403, "Only LEVELx.EDT");
		} else {
			char file[2048];
			snprintf(file, sizeof(file), "%s/%s", _data_dir, name);
			if (!strcmp(method, "DELETE")) {
				unlink(file);
				respond_text(fd, 200, "OK");
			} else if (content_length <= 0 || content_length > MAX_BODY) {
				respond_text(fd, 413, "Bad Length");
			} else {
				char *data = (char *)malloc(content_length);
				size_t have = body_len < (size_t)content_length ? body_len : (size_t)content_length;
				memcpy(data, body, have);
				while (have < (size_t)content_length) {
					const ssize_t n = recv(fd, data + have, content_length - have, 0);
					if (n <= 0) {
						break;
					}
					have += n;
				}
				if (have != (size_t)content_length) {
					respond_text(fd, 400, "Short Body");
				} else {
					/* written next to it, then renamed: the game never reads half a file */
					char tmp[2100];
					snprintf(tmp, sizeof(tmp), "%s.tmp", file);
					FILE *fp = fopen(tmp, "wb");
					const int ok = fp && fwrite(data, 1, have, fp) == have;
					if (fp) {
						fclose(fp);
					}
					if (ok && rename(tmp, file) == 0) {
						respond_text(fd, 200, "OK");
					} else {
						unlink(tmp);
						respond_text(fd, 500, "Write Error");
					}
				}
				free(data);
			}
		}
	} else {
		respond_text(fd, 405, "Method Not Allowed");
	}
	free(req);
}

static void *serve(void *arg) {
	for (;;) {
		const int fd = accept(_listen_fd, 0, 0);
		if (fd < 0) {
			if (errno == EINTR) {
				continue;
			}
			break;
		}
		handle(fd);
		close(fd);
	}
	return 0;
}

int server_start(const char *editor_dir, const char *data_dir, const char *token) {
	snprintf(_editor_dir, sizeof(_editor_dir), "%s", editor_dir);
	snprintf(_data_dir, sizeof(_data_dir), "%s", data_dir);
	snprintf(_token, sizeof(_token), "%s", token);
	_listen_fd = socket(AF_INET, SOCK_STREAM, 0);
	if (_listen_fd < 0) {
		return -1;
	}
	struct sockaddr_in addr;
	memset(&addr, 0, sizeof(addr));
	addr.sin_family = AF_INET;
	addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	addr.sin_port = 0; /* any free port */
	socklen_t alen = sizeof(addr);
	if (bind(_listen_fd, (struct sockaddr *)&addr, sizeof(addr)) < 0 || listen(_listen_fd, 16) < 0 ||
		getsockname(_listen_fd, (struct sockaddr *)&addr, &alen) < 0) {
		close(_listen_fd);
		return -1;
	}
	pthread_t thread;
	if (pthread_create(&thread, 0, serve, 0) != 0) {
		close(_listen_fd);
		return -1;
	}
	pthread_detach(thread);
	return ntohs(addr.sin_port);
}
