// Gridline - K-807: two faults of libplum 0.6.0 that Gridline repairs. Everything stays on 127.0.0.1; no router is asked.
//  1. A PCP request asks for the lease in network byte order (it asked for 17 years instead of 2 hours).
//  2. The control address in a router's UPnP description is not read from freed memory (AddressSanitizer: red before).
// Linux only (see CMakeLists.txt); skipped (77) where 127.0.0.1 gives no socket.
#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include "net.h"
#include "pcp.h"
#include "timestamp.h"
#include "upnp.h"

static int failed = 0;

static void expect(int cond, const char *what) {
	printf("%s - %s\n", cond ? "ok" : "not ok", what);
	failed += !cond;
}

// A socket on 127.0.0.1 with a free port; -1 when there is none.
static int local_socket(int type, struct sockaddr_in *at) {
	const int s = socket(AF_INET, type, 0);
	if (s < 0)
		return -1;
	const struct timeval patience = {10, 0};
	setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &patience, sizeof patience);
	memset(at, 0, sizeof *at);
	at->sin_family = AF_INET;
	at->sin_addr.s_addr = htonl(INADDR_LOOPBACK);
	socklen_t len = sizeof *at;
	if (bind(s, (struct sockaddr *)at, sizeof *at) || getsockname(s, (struct sockaddr *)at, &len)) {
		close(s);
		return -1;
	}
	return s;
}

static const char description[] =
    "<?xml version=\"1.0\"?><root xmlns=\"urn:schemas-upnp-org:device-1-0\"><device><serviceList><service>"
    "<serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType><controlURL>/control/here</controlURL>"
    "</service></serviceList></device></root>";

// The web server of a pretended router: one request, one answer.
static void *serve(void *arg) {
	const int c = accept(*(const int *)arg, NULL, NULL);
	if (c < 0)
		return NULL;
	char got[4096];
	size_t n = 0;
	while (n < sizeof got - 1) {
		const ssize_t r = recv(c, got + n, sizeof got - 1 - n, 0);
		if (r <= 0)
			break;
		n += (size_t)r;
		got[n] = '\0';
		if (strstr(got, "\r\n\r\n"))
			break;
	}
	char head[200];
	const int h = snprintf(head, sizeof head, "HTTP/1.1 200 OK\r\nContent-Type: text/xml\r\nContent-Length: %zu\r\nConnection: close\r\n\r\n",
	                       sizeof description - 1);
	if (send(c, head, (size_t)h, MSG_NOSIGNAL) < 0 || send(c, description, sizeof description - 1, MSG_NOSIGNAL) < 0)
		perror("send");
	close(c);
	return NULL;
}

int main(void) {
	struct sockaddr_in at, mine, web;
	const int router = local_socket(SOCK_DGRAM, &at), own = local_socket(SOCK_DGRAM, &mine), other = local_socket(SOCK_DGRAM, &mine);
	int http = local_socket(SOCK_STREAM, &web);
	if (router < 0 || own < 0 || other < 0 || http < 0 || listen(http, 1)) {
		printf("skipped: no sockets on 127.0.0.1 here\n");
		return 77;
	}

	// 1. the request itself is looked at; nobody answers it
	pcp_impl_t pcp;
	memset(&pcp, 0, sizeof pcp);
	pcp.sock = own;
	pcp.mcast_sock = other;
	client_mapping_t mapping;
	memset(&mapping, 0, sizeof mapping);
	mapping.protocol = PLUM_IP_PROTOCOL_UDP;
	mapping.internal_port = 4000;
	addr_record_t gateway;
	memset(&gateway, 0, sizeof gateway);
	memcpy(&gateway.addr, &at, sizeof at);
	gateway.len = sizeof at;
	protocol_map_output_t output;
	addr_record_t self;
	const int offline = net_get_default_interface(AF_INET, &self);  // (a request carries this computer's own address)
	if (!offline)
		(void)pcp_impl_map(&pcp, &mapping, &output, 7200, &gateway, current_timestamp() + 50);
	unsigned char request[PCP_MAX_PAYLOAD_LENGTH] = {0};
	const ssize_t size = offline ? 0 : recv(router, request, sizeof request, 0);
	const unsigned long lease = (unsigned long)request[4] << 24 | (unsigned long)request[5] << 16 | (unsigned long)request[6] << 8 | request[7];
	if (offline) {
		printf("# skipped: PCP, this computer has no network\n");
	} else {
		printf("# a PCP request of %zd bytes asks for %lu s\n", size, lease);
		expect(size == 60 && request[0] == 2 && request[1] == 1, "PCP: a request for a mapping arrives");
		expect(lease == 7200, "PCP: it asks for two hours");
	}

	// 2. a pretended router's description
	pthread_t server;
	if (pthread_create(&server, NULL, serve, &http)) {
		printf("skipped: no thread\n");
		return 77;
	}
	char location[100], control[100];
	snprintf(location, sizeof location, "http://127.0.0.1:%u/description.xml", (unsigned)ntohs(web.sin_port));
	snprintf(control, sizeof control, "http://127.0.0.1:%u/control/here", (unsigned)ntohs(web.sin_port));
	upnp_impl_t upnp;
	memset(&upnp, 0, sizeof upnp);
	upnp.sock = own;
	upnp.location_url = location;
	const int result = upnp_impl_query_control_url(&upnp, current_timestamp() + 10000);
	pthread_join(server, NULL);
	expect(result == PROTOCOL_ERR_SUCCESS, "UPnP: a router's description is read");
	expect(upnp.control_url && !strcmp(upnp.control_url, control), "UPnP: with the address for its commands");
	free(upnp.control_url);
	close(router);
	close(own);
	close(other);
	close(http);
	printf("%d failed\n", failed);
	return failed ? 1 : 0;
}
