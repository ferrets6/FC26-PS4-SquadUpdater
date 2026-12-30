// HTTPS downloads with the PS4's own library
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <orbis/libkernel.h>
#include <orbis/Sysmodule.h>

#include "http.h"

#define SECONDS 1000000

int sceNetPoolCreate(const char *name, int size, int flags);
int sceSslInit(size_t pool);
int sceHttpInit(int net, int ssl, size_t pool);
int sceHttpCreateTemplate(int http, const char *agent, int version, int proxy);
int sceHttpSetConnectTimeOut(int id, uint32_t usec);
int sceHttpSetRecvTimeOut(int id, uint32_t usec);
int sceHttpSetResponseHeaderMaxSize(int id, size_t size);
int sceHttpCreateConnectionWithURL(int template, const char *url, bool keep_alive);
int sceHttpDeleteConnection(int id);
int sceHttpCreateRequestWithURL(int connection, int method, const char *url, uint64_t size);
int sceHttpDeleteRequest(int id);
int sceHttpSendRequest(int request, const void *data, size_t size);
int sceHttpGetStatusCode(int request, int *status);
int sceHttpReadData(int request, void *data, size_t size);

static int template = -1;

static int http_init(void)
{
	sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_NET);
	sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_SSL);
	sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_HTTP);
	int net, ssl, http;
	if ( (net = sceNetPoolCreate("fcsquads", 64 << 10, 0)) < 0 )
		return net;
	if ( (ssl = sceSslInit(304 << 10)) < 0 )
		return ssl;
	if ( (http = sceHttpInit(net, ssl, 256 << 10)) < 0 )
		return http;
	if ( (template = sceHttpCreateTemplate(http, "FCSquadUpdater/1.0", 2, 1)) < 0 )
		return template;
	sceHttpSetConnectTimeOut(template, 15 * SECONDS);
	sceHttpSetResponseHeaderMaxSize(template, 32 << 10); // GitHub sends almost 6 KB
	sceHttpSetRecvTimeOut(template, 30 * SECONDS);
	return 0;
}

// Download url and give it to write() piece by piece. Returns 0, or a negative error.
int http_get(const char *url, bool (*write)(const void *, size_t))
{
	static uint8_t buf[0x10000];
	int ret, status = 0, request = -1;
	if (template < 0 && (ret = http_init()) < 0)
		return ret;
	int connection = ret = sceHttpCreateConnectionWithURL(template, url, false);
	if (ret < 0)
		return ret;
	if ( (ret = request = sceHttpCreateRequestWithURL(connection, 0, url, 0)) < 0 )
		goto exit;
	if ( (ret = sceHttpSendRequest(request, NULL, 0)) < 0 )
		goto exit;
	if ( (ret = sceHttpGetStatusCode(request, &status)) < 0 )
		goto exit;
	if (status != 200) {
		ret = -status;
		goto exit;
	}
	while ( (ret = sceHttpReadData(request, buf, sizeof(buf))) > 0 )
		if (!write(buf, ret)) {
			ret = -1;
			break;
		}

exit:
	if (request >= 0)
		sceHttpDeleteRequest(request);
	sceHttpDeleteConnection(connection);
	return ret;
}
