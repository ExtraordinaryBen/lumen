/* What LuaSocket's POSIX build (usocket.c, inet.c, options.c, tcp.c, udp.c) needs beyond nxdk's lwIP sockets, force-included
 * into each of its files on the original Xbox (-include), as xsdk_compat.h is for the 360. lwIP has no IGMP here
 * (LWIP_IGMP is 0), so the multicast names exist only to compile: setting those options fails at run time and LuaSocket
 * reports it as it reports any failed call. */
#ifndef LUMEN_LUASOCKET_NXDK_COMPAT_H
#define LUMEN_LUASOCKET_NXDK_COMPAT_H

#include <sys/time.h> /* before lwIP's sockets.h, whose select takes this struct timeval */
#include <netdb.h>
#include <netinet/in.h>
#include <stddef.h>
#include <sys/socket.h>

/* Each on its own: lwIP defines some of these and not the rest. */
#ifndef IP_MULTICAST_IF
#define IP_MULTICAST_IF 9
#endif
#ifndef IP_MULTICAST_TTL
#define IP_MULTICAST_TTL 10
#endif
#ifndef IP_MULTICAST_LOOP
#define IP_MULTICAST_LOOP 11
#endif
#ifndef IP_ADD_MEMBERSHIP
#define IP_ADD_MEMBERSHIP 12
#endif
#ifndef IP_DROP_MEMBERSHIP
#define IP_DROP_MEMBERSHIP 13
#endif
#ifndef IPV6_UNICAST_HOPS
#define IPV6_UNICAST_HOPS 4
#endif
#ifndef IPV6_MULTICAST_IF
#define IPV6_MULTICAST_IF 9
#endif
#ifndef IPV6_MULTICAST_HOPS
#define IPV6_MULTICAST_HOPS 10
#endif
#ifndef IPV6_MULTICAST_LOOP
#define IPV6_MULTICAST_LOOP 11
#endif
#ifndef IPV6_ADD_MEMBERSHIP
#define IPV6_ADD_MEMBERSHIP 12
#endif
#ifndef IPV6_DROP_MEMBERSHIP
#define IPV6_DROP_MEMBERSHIP 13
#endif

typedef unsigned short u_short;

/* No signals here, and lwIP's resolver reports fewer errors than getaddrinfo's usual set. */
#ifndef SIGPIPE
#define SIGPIPE 13
#endif
#ifndef EAI_AGAIN
#define EAI_AGAIN 205
#endif
#ifndef EAI_BADFLAGS
#define EAI_BADFLAGS 206
#endif
#ifndef EAI_SOCKTYPE
#define EAI_SOCKTYPE 207
#endif
#ifndef EAI_SYSTEM
#define EAI_SYSTEM 208
#endif

#ifndef SO_DONTROUTE
#define SO_DONTROUTE 0x0010
#endif

struct lumen_ip_mreq {
	struct in_addr imr_multiaddr;
	struct in_addr imr_interface;
};
#ifndef ip_mreq
#define ip_mreq lumen_ip_mreq
#endif

struct lumen_ipv6_mreq {
	struct in6_addr ipv6mr_multiaddr;
	unsigned int ipv6mr_interface;
};
#ifndef ipv6_mreq
#define ipv6_mreq lumen_ipv6_mreq
#endif

/* getnameinfo, numeric only: lwIP has no reverse lookup, so a name asked for comes back as the address (nxdk_compat.c). */
#ifndef NI_MAXHOST
#define NI_MAXHOST 1025
#define NI_MAXSERV 32
#define NI_NUMERICHOST 0x01
#define NI_NUMERICSERV 0x02
#define NI_NAMEREQD 0x04
#define NI_DGRAM 0x10
#endif
int getnameinfo(const struct sockaddr *address, socklen_t length, char *host, socklen_t host_length, char *service,
	socklen_t service_length, int flags);
int gethostname(char *name, size_t length);
struct hostent *gethostbyaddr(const void *address, socklen_t length, int family);
const char *hstrerror(int error);

#endif
