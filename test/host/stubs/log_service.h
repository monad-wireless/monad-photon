#ifndef STUB_LOG_SERVICE_H
#define STUB_LOG_SERVICE_H
#define MAX_ARGC 12
typedef struct {
	const char *cmd;
	void (*fn)(void *arg);
	void *reserved[2];
} log_item_t;
void log_service_add_table(log_item_t *tbl, int len);
int  parse_param(char *buf, char **argv);
#endif
