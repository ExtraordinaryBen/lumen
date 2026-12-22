/* The resolver calls nxdk_compat.h declares, on lwIP's getaddrinfo and inet_ntop. */
#include "nxdk_compat.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>

int getnameinfo(const struct sockaddr *address, socklen_t length, char *host, socklen_t host_length, char *service,
	socklen_t service_length, int flags)
{
	if (address == NULL || address->sa_family != AF_INET || length < sizeof(struct sockaddr_in))
		return EAI_FAMILY;
	/* No reverse lookup: a name required can't be had. */
	if (flags & NI_NAMEREQD)
		return EAI_NONAME;
	const struct sockaddr_in *in = (const struct sockaddr_in *)address;
	if (host != NULL && host_length > 0 && inet_ntop(AF_INET, &in->sin_addr, host, host_length) == NULL)
		return EAI_FAIL;
	if (service != NULL && service_length > 0) {
		const int written = snprintf(service, service_length, "%u", (unsigned)ntohs(in->sin_port));
		if (written < 0 || (socklen_t)written >= service_length)
			return EAI_FAIL;
	}
	return 0;
}

int gethostname(char *name, size_t length)
{
	snprintf(name, length, "xbox");
	return 0;
}

static struct in_addr host_address;
static char *host_addresses[2];
static char *host_aliases[1];
static char host_name[NI_MAXHOST];
static struct hostent host;

/* No reverse lookup: the name is the address as text. */
struct hostent *gethostbyaddr(const void *address, socklen_t length, int family)
{
	char text[INET_ADDRSTRLEN];
	if (family != AF_INET || length != sizeof(struct in_addr) || inet_ntop(AF_INET, address, text, sizeof text) == NULL)
		return NULL;
	memcpy(&host_address, address, sizeof host_address);
	host_addresses[0] = (char *)&host_address;
	host_addresses[1] = NULL;
	host_aliases[0] = NULL;
	snprintf(host_name, sizeof host_name, "%s", text);
	host = (struct hostent){ host_name, host_aliases, AF_INET, sizeof(struct in_addr), host_addresses };
	return &host;
}

const char *hstrerror(int error)
{
	switch (error) {
	case 1: return "host not found";
	case 2: return "try again";
	case 3: return "unrecoverable name server error";
	case 4: return "no address for the name";
	default: return "unknown resolver error";
	}
}
