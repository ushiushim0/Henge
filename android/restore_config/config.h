/* Android: upstream's settings for the vendored restore tools, adjusted for Linux's libc (bionic). */
#include "../../third_party/restore_config/config.h"
#undef HAVE_SO_NOSIGPIPE /* Linux: MSG_NOSIGNAL per send, and SIGPIPE is ignored (host/vm.c) */
#undef HAVE_NET_IF_DL_H  /* BSD's link-level sockaddr; Linux has AF_PACKET's */
#define HAVE_NETPACKET_PACKET_H 1
#define HAVE_PPOLL 1
