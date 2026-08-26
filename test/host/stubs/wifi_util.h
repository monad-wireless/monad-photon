#ifndef STUB_WIFI_UTIL_H
#define STUB_WIFI_UTIL_H
int wext_private_command(const char *ifname, char *cmd, int show_msg);
int wext_private_command_with_retval(const char *ifname, char *cmd,
                                     char *ret_buf, int ret_len);
#endif
