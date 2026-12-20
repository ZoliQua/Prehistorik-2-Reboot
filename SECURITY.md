# Security Policy

## Supported versions

Only the latest release on the `main` branch of Prehistorik 2 Reboot receives fixes.

## Reporting a vulnerability

Please **do not** open a public issue for security problems.
Email **zoltan.dul@gmail.com** with a description, steps to reproduce and the affected
version or commit. You will get an answer within 7 days.

The port reads the game data files you point it at and writes only a small settings
file (`settings.cfg` in the user preferences folder, or IndexedDB in the browser).
It has no server component and sends nothing over the network. Malformed data files
are the main attack surface; reports of crashes on crafted files are welcome.
