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
 * Stub - to be implemented.
 * ================================================================ */
void serveChunkRequest(int listenSd, const char *chunksDir) {
    (void)listenSd;
    (void)chunksDir;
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
