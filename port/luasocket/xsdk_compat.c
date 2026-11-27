/* The resolver calls xsdk_compat.h declares, on xsdk's getaddrinfo and inet_ntop. */
#include "xsdk_compat.h"

#include <arpa/inet.h>
#include <stdio.h>
#include <string.h>

int h_errno;

int getnameinfo(const struct sockaddr *address, socklen_t length, char *host, socklen_t host_length, char *service,
	socklen_t service_length, int flags)
{
	if (address == NULL || address->sa_family != AF_INET || length < sizeof(struct sockaddr_in))
		return EAI_FAMILY;
	/* No reverse lookup in XAM: a name required can't be had. */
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

static struct in_addr host_address;
static char *host_addresses[2];
static char *host_aliases[1];
static char host_name[NI_MAXHOST];
static struct hostent host;

static struct hostent *host_of(const char *name, struct in_addr address)
{
	host_address = address;
	host_addresses[0] = (char *)&host_address;
	host_addresses[1] = NULL;
	host_aliases[0] = NULL;
	snprintf(host_name, sizeof host_name, "%s", name);
	host = (struct hostent){ host_name, host_aliases, AF_INET, sizeof(struct in_addr), host_addresses };
	h_errno = 0;
	return &host;
}

struct hostent *gethostbyname(const char *name)
{
	const struct addrinfo hints = { .ai_family = AF_INET };
	struct addrinfo *found = NULL;
	const int error = getaddrinfo(name, NULL, &hints, &found);
	if (error != 0 || found == NULL) {
		h_errno = error == EAI_AGAIN ? TRY_AGAIN : HOST_NOT_FOUND;
		return NULL;
	}
	struct hostent *result = host_of(name, ((const struct sockaddr_in *)found->ai_addr)->sin_addr);
	freeaddrinfo(found);
	return result;
}

/* No reverse lookup in XAM: the name is the address as text. */
struct hostent *gethostbyaddr(const void *address, socklen_t length, int family)
{
	char text[INET_ADDRSTRLEN];
	if (family != AF_INET || length != sizeof(struct in_addr) ||
		inet_ntop(AF_INET, address, text, sizeof text) == NULL) {
		h_errno = HOST_NOT_FOUND;
		return NULL;
	}
	struct in_addr in;
	memcpy(&in, address, sizeof in);
	return host_of(text, in);
}

const char *hstrerror(int error)
{
	switch (error) {
	case HOST_NOT_FOUND:
		return "host not found";
	case TRY_AGAIN:
		return "try again";
	case NO_RECOVERY:
		return "unrecoverable name server error";
	case NO_DATA:
		return "no address for the name";
	default:
		return "unknown resolver error";
	}
}

char *inet_ntoa(struct in_addr address)
{
	static char text[INET_ADDRSTRLEN];
	if (inet_ntop(AF_INET, &address, text, sizeof text) == NULL)
		text[0] = '\0';
	return text;
}
