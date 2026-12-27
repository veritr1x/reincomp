/* Run on Linux with cc -pthread -Itools/tests/nx_host tools/tests/test_loop.c */
#include <assert.h>
#include <stdio.h>
#include "../../source/server/nxgo_network.c"

static int listen_at(uint16_t port) {
  LinuxAddress bind_to = { 2, htons(port), htonl(INADDR_LOOPBACK), {0} };
  int fd = nxgo_network(198, 2, 1, 0, 0, 0, 0);
  assert(fd >= NET_BASE);
  assert(!nxgo_network(200, fd, (long)&bind_to, sizeof bind_to, 0, 0, 0));
  assert(!nxgo_network(201, fd, 16, 0, 0, 0, 0));
  return fd;
}

static void monitor(int fd) {
  EpEvent event = {IN | OUT, 0, (uint64_t)fd};
  assert(!nxgo_network(21, EPOLL_FD, 1, fd, (long)&event, 0, 0));
}

static void expect(int fd, int mask) {
  EpEvent event;
  int count = nxgo_network(22, EPOLL_FD, (long)&event, 1, 1000, 0, 0);
  assert(count == 1 && event.data == (uint64_t)fd && (int)event.events == mask);
}

enum { TOTAL = 8208720 };
static unsigned char data[TOTAL], result[TOTAL];

static void *receive_all(void *arg) {
  int client = *(int *)arg;
  int done = 0;
  while (done < TOTAL) {
    long n = nx_loop_recv(client, result + done, 3777, 0);
    assert(n > 0 && done + n <= TOTAL);
    done += n;
  }
  assert(!nx_loop_recv(client, result, 1, 0));
  nx_loop_close(client);
  return NULL;
}

int main(void) {
  int listener = listen_at(40080);
  unsigned len = sizeof(LinuxAddress);
  LinuxAddress addr;
  EpEvent ignored;
  monitor(listener);
  assert(nx_loop_open(40081) == -1 && errno == ECONNREFUSED);
  assert(!nxgo_network(22, EPOLL_FD, (long)&ignored, 1, 2, 0, 0));
  for (int k = 0; k < 256; ++k) {
    int client = nx_loop_open(40080);
    assert(client >= NET_BASE);
    expect(listener, IN);
    int server = nxgo_network(242, listener, (long)&addr, (long)&len, 0, 0, 0);
    assert(server >= NET_BASE && ntohs(addr.port) == nx_loop_port(client, 0));
    assert(nxgo_network(242, listener, 0, 0, 0, 0, 0) == -11);
    monitor(server);
    expect(server, OUT);
    assert(nxgo_fd_io(63, server, (long)result, 32) == -11);
    assert(nx_loop_send(client, "test", 4, 0) == 4);
    expect(server, IN);
    assert(nxgo_fd_io(63, server, (long)result, 32) == 4 && !memcmp(result, "test", 4));
    assert(nxgo_fd_io(64, server, (long)"hello", 5) == 5);
    assert(nx_loop_poll(client, POLLIN) == POLLIN);
    assert(nx_loop_recv(client, result, 3, MSG_PEEK) == 3 && !memcmp(result, "hel", 3));
    assert(nx_loop_available(client) == 5);
    assert(nx_loop_recv(client, result, 10, 0) == 5 && !memcmp(result, "hello", 5));
    assert(nx_loop_recv(client, result, 10, MSG_DONTWAIT) < 0 && errno == EAGAIN);
    nx_loop_close(client);
    assert(nxgo_fd_io(63, server, (long)result, 10) == 0);
    assert(nxgo_fd_io(64, server, (long)result, 10) == -32);
    assert(nxgo_fd_io(57, server, 0, 0) == 0);
  }
  for (int i = 0; i < TOTAL; ++i) data[i] = (unsigned char)(i ^ (i >> 7));
  int client = nx_loop_open(40080);
  int server = nxgo_network(242, listener, 0, 0, 0, 0, 0);
  monitor(server);
  expect(server, OUT);
  int pos = nxgo_fd_io(64, server, (long)data, TOTAL);
  assert(pos == CAPACITY && nxgo_fd_io(64, server, (long)data, 1) == -11);
  pthread_t receiver;
  assert(!pthread_create(&receiver, NULL, receive_all, &client));
  while (pos < TOTAL) {
    long n = nxgo_fd_io(64, server, (long)(data + pos), TOTAL - pos);
    if (n == -11) { expect(server, OUT); continue; }
    assert(n > 0);
    pos += n;
  }
  assert(!nxgo_network(210, server, 1, 0, 0, 0, 0));
  assert(!pthread_join(receiver, NULL));
  assert(!memcmp(data, result, TOTAL));
  nxgo_fd_io(57, server, 0, 0);
  for (int i = 0; i < QUEUE; i++) {
    int fd = nx_loop_open(40080);
    assert(fd >= NET_BASE);
    nx_loop_close(fd);
  }
  assert(nx_loop_open(40080) < 0 && errno == EAGAIN);
  nxgo_fd_io(57, listener, 0, 0);
  for (int i = 0; i < NET_MAX; ++i) assert(channels[i].kind == FREE);
  puts("Loopback: 256 reconnects, 8208720 bytes, shutdown and queue tests passed");
}
