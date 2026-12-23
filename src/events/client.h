#pragma once
#include "common/rtime.h"

void tcp_client_handler();
void do_tcp_client(char *addr, char *port, void *handler, char *mesg, int proto, void *data, int tls);
void do_tcp_client_buffer(char *addr, char *port, void *handler, uv_buf_t* buffer, size_t buflen, int proto, void *data, int tls);
void tcp_on_read(uv_stream_t* tcp, ssize_t nread, const uv_buf_t *buf);
void on_write(uv_write_t* req, int status);
char* tcp_client(void *arg);
char* unix_tcp_client(context_arg* carg);
void tcp_client_closed(uv_handle_t *handle);
void tcp_client_close(uv_handle_t *handle);
void unix_tcp_client_del(context_arg *carg);
void tcp_client_del(context_arg *carg);
void tcp_client_connect(void *arg);
void unix_client_connect(void *arg);
/* 1 = proceed with connect, 0 = docker socket is absent (ENOENT), skip this tick. */
int unix_client_docker_sock_probe(context_arg *carg);
/* 1 = this libuv status means the docker daemon is not accepting connections. */
int docker_endpoint_down(int status);
/* 1 = docker_labels soft failure: one info line, then silence. 0 = caller logs L_ERROR. */
int docker_endpoint_note_connect_fail(context_arg *carg, int status);
void docker_endpoint_note_connect_ok(context_arg *carg);
/* 1 = docker_labels connect never finished; the timeout is the absent signal. */
int docker_endpoint_note_timeout(context_arg *carg);
void tcp_client_handler();
void tcp_client_start_app(context_arg *carg);
void tcp_client_fail_session(context_arg *carg);
int tcp_client_write(context_arg *carg, const void *data, size_t len);
