/* ================================================================
 * chunk_transfer.c - Peer-to-peer Chunk Transfer (TCP unicast)
 *
 * Author: Elijah Heimsoth
 * Date: 05-04-2026
 *
 * Implements both halves of Lab 7's peer-to-peer chunk pipeline.
 * See chunk_transfer.h for the public API.
 * ================================================================ */

/* C library headers */
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <errno.h>
#include <inttypes.h>

/* POSIX/system headers */
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

/* Project headers */
#include "libs/cJSON.h"
#include "file_registry.h"
#include "file_processing.h"
#include "chunk_transfer.h"

/* ================================================================
 * setupChunkListener():
 * Open a TCP listening socket on an ephemeral port (kernel picks),
 * read back the assigned port via getsockname().
 *
 * Parameters:
 *   listenSd   - out: TCP socket descriptor
 *   listenPort - out: assigned port (host byte order)
 *
 * Returns: 0 on success, -1 on error.
 * ================================================================ */
int setupChunkListener(int *listenSd, int *listenPort) {
    // Step 1: Create a TCP (SOCK_STREAM) socket.
    int sd = socket(AF_INET, SOCK_STREAM, 0);
    if (sd < 0) {
        perror("socket(SOCK_STREAM)");
        return -1;
    }

    /* ----------------------------------------------------------
     * Step 2: Bind to (INADDR_ANY, port=0).
     * port=0 asks the kernel to pick any free port.
     * ---------------------------------------------------------- */
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family      = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port        = htons(0);

    if (bind(sd, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        perror("bind(TCP listener)");
        close(sd);
        return -1;
    }

    /* ----------------------------------------------------------
     * Step 3: Mark the socket as a listener with backlog 8.
     * Backlog only matters when this client is mid-retrieve and
     * not in accept() - then incoming TCP connects queue here.
     * ---------------------------------------------------------- */
    if (listen(sd, 8) < 0) {
        perror("listen");
        close(sd);
        return -1;
    }

    /* ----------------------------------------------------------
     * Step 4: Read back the kernel-assigned port via getsockname.
     * This is the port we'll later bind the UDP socket to so the
     * server's recvfrom-captured source port equals this listener's
     * port.
     * ---------------------------------------------------------- */
    socklen_t addrLen = sizeof(addr);
    if (getsockname(sd, (struct sockaddr *)&addr, &addrLen) < 0) {
        perror("getsockname");
        close(sd);
        return -1;
    }

    *listenSd   = sd;
    *listenPort = ntohs(addr.sin_port);
    return 0;
}

/* ================================================================
 * serveChunkRequest():
 * Accept ONE incoming getChunk connection, parse the JSON request,
 * stream the requested chunk's raw bytes from CHUNKS/<chunkName>,
 * close. Brief blocking serve. Caller's select() loop invokes this
 * when listenSd is readable.
 *
 * Parameters:
 *   listenSd   - TCP listen socket
 *   chunksDir  - path to local CHUNKS/ directory
 * ================================================================ */
void serveChunkRequest(int listenSd, const char *chunksDir) {
    // Step 1: accept the incoming connection.
    struct sockaddr_in peerAddr;
    socklen_t peerLen = sizeof(peerAddr);
    int conn = accept(listenSd, (struct sockaddr *)&peerAddr, &peerLen);
    if (conn < 0) {
        perror("accept");
        return;
    }

    char peerIP[INET_ADDRSTRLEN];
    inet_ntop(AF_INET, &peerAddr.sin_addr, peerIP, sizeof(peerIP));
    int peerPort = ntohs(peerAddr.sin_port);

    // Step 2: read the request JSON.
    char buf[1024];
    ssize_t n = recv(conn, buf, sizeof(buf) - 1, 0);
    if (n <= 0) {
        close(conn);
        return;
    }
    buf[n] = '\0';

    // Step 3: parse and validate the request.
    cJSON *req = cJSON_Parse(buf);
    if (req == NULL) {
        printf("  -> Malformed getChunk from %s:%d, dropping\n", peerIP, peerPort);
        close(conn);
        return;
    }

    const char *reqType   = cJSON_GetStringValue(cJSON_GetObjectItem(req, "requestType"));
    const char *chunkName = cJSON_GetStringValue(cJSON_GetObjectItem(req, "chunkName"));
    if (reqType == NULL || strcmp(reqType, "getChunk") != 0 || chunkName == NULL) {
        printf("  -> Invalid getChunk fields from %s:%d, dropping\n", peerIP, peerPort);
        cJSON_Delete(req);
        close(conn);
        return;
    }

    printf("  -> getChunk %.16s... from %s:%d\n", chunkName, peerIP, peerPort);

    /* ----------------------------------------------------------
     * Step 4: open the chunk file under CHUNKS/.
     * On miss: close without writing. The requester sees the
     * premature close and treats it as a peer error.
     * ---------------------------------------------------------- */
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s", chunksDir, chunkName);
    FILE *fp = fopen(path, "rb");
    if (fp == NULL) {
        printf("    chunk not found at %s, closing\n", path);
        cJSON_Delete(req);
        close(conn);
        return;
    }

    /* ----------------------------------------------------------
     * Step 5: stream raw bytes via fread/send loop.
     * The inner send loop guards against partial sends.
     * send() can return less than requested.
     * ---------------------------------------------------------- */
    unsigned char chunkBuf[8192];
    size_t r;
    while ((r = fread(chunkBuf, 1, sizeof(chunkBuf), fp)) > 0) {
        size_t off = 0;
        while (off < r) {
            ssize_t s = send(conn, chunkBuf + off, r - off, 0);
            if (s < 0) {
                perror("send(chunk)");
                fclose(fp);
                cJSON_Delete(req);
                close(conn);
                return;
            }
            off += (size_t)s;
        }
    }

    fclose(fp);
    cJSON_Delete(req);
    close(conn);
}

/* ================================================================
 * retrieveFile():
 * Stub - to be implemented.
 * ================================================================ */
int retrieveFile(struct FileInfo *aggregated, const char *myIP,
                 int myListenPort) {
    (void)aggregated;
    (void)myIP;
    (void)myListenPort;
    return -1;
}
