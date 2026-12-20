#ifndef PRE2_EDITOR_SERVER_H__
#define PRE2_EDITOR_SERVER_H__

/* starts the server on 127.0.0.1, returns its port (or -1) */
int server_start(const char *editor_dir, const char *data_dir, const char *token);

#endif
