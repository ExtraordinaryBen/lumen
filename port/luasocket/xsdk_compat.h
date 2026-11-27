/* What LuaSocket's POSIX build (usocket.c, inet.c, options.c, tcp.c, udp.c) needs beyond xsdk's sockets, force-included
 * into each of its files on the console (-include). xsdk's sockets are XAM's, IPv4 only (xsdk include/sys/socket.h), so
 * the IPv6 names here exist only to compile: socket(AF_INET6, ...) and the IPv6 options fail at run time, and LuaSocket
 * reports that as it reports any failed call. The numbers are Winsock's, which XAM takes as they are. */
#ifndef LUMEN_LUASOCKET_XSDK_COMPAT_H
#define LUMEN_LUASOCKET_XSDK_COMPAT_H

#include <stdint.h>
#include <netdb.h>
#include <netinet/in.h>
#include <sys/socket.h>

/* inet.c's own inet_aton, as on Windows; xsdk has inet_pton. */
#define LUASOCKET_INET_ATON

#define AF_INET6 23
#define PF_INET6 AF_INET6
#define IPPROTO_IPV6 41
#define INET6_ADDRSTRLEN 46

#define SO_DONTROUTE 0x0010

#define IP_MULTICAST_IF 9
#define IP_MULTICAST_TTL 10
#define IP_MULTICAST_LOOP 11
#define IP_ADD_MEMBERSHIP 12
#define IP_DROP_MEMBERSHIP 13

#define IPV6_UNICAST_HOPS 4
#define IPV6_MULTICAST_IF 9
#define IPV6_MULTICAST_HOPS 10
#define IPV6_MULTICAST_LOOP 11
#define IPV6_ADD_MEMBERSHIP 12
#define IPV6_DROP_MEMBERSHIP 13
#define IPV6_V6ONLY 27

struct in6_addr {
	uint8_t s6_addr[16];
};
#define IN6ADDR_ANY_INIT { { 0 } }

struct sockaddr_in6 {
	sa_family_t sin6_family;
	in_port_t sin6_port;
	uint32_t sin6_flowinfo;
	struct in6_addr sin6_addr;
	uint32_t sin6_scope_id;
};

struct ip_mreq {
	struct in_addr imr_multiaddr;
	struct in_addr imr_interface;
};

struct ipv6_mreq {
	struct in6_addr ipv6mr_multiaddr;
	unsigned int ipv6mr_interface;
};

/* getnameinfo, numeric only: XAM's DNS has no reverse lookup, so a host name asked for comes back as the address. */
#define NI_MAXHOST 1025
#define NI_MAXSERV 32
#define NI_NUMERICHOST 0x01
#define NI_NUMERICSERV 0x02
#define NI_NAMEREQD 0x04
#define NI_DGRAM 0x10
int getnameinfo(const struct sockaddr *address, socklen_t length, char *host, socklen_t host_length, char *service,
	socklen_t service_length, int flags);

/* The old resolver, on getaddrinfo: one IPv4 address per name, in a static record, as POSIX allows. */
struct hostent {
	char *h_name;
	char **h_aliases;
	int h_addrtype;
	int h_length;
	char **h_addr_list;
};
#define h_addr h_addr_list[0]
#define HOST_NOT_FOUND 1
#define TRY_AGAIN 2
#define NO_RECOVERY 3
#define NO_DATA 4
extern int h_errno;
struct hostent *gethostbyname(const char *name);
struct hostent *gethostbyaddr(const void *address, socklen_t length, int family);
const char *hstrerror(int error);

/* An IPv4 address as dotted text, in a static buffer. */
char *inet_ntoa(struct in_addr address);

#endif
