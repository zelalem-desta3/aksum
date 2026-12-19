#ifndef AKSUM_DIST_PKG_H
#define AKSUM_DIST_PKG_H

#include <stdbool.h>
#include <stddef.h>

#ifndef AKSUM_DIST_VERSION
#define AKSUM_DIST_VERSION "3.0.1"
#endif

/* First-run, environment health, setup, safe update, and clean uninstall */
int dist_cmd_doctor(const char *argv0, int argc, char **argv);
int dist_cmd_setup(const char *argv0, int argc, char **argv);
int dist_cmd_update(const char *argv0, int argc, char **argv);
int dist_cmd_uninstall(const char *argv0, int argc, char **argv);

/* Application bundle packaging, verification, installation, and publishing */
int dist_cmd_package_app(const char *argv0, int argc, char **argv);
int dist_cmd_install_app(const char *argv0, int argc, char **argv);
int dist_cmd_publish_app(const char *argv0, int argc, char **argv);

#endif
