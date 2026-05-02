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
 * Stub - to be implemented.
 * ================================================================ */
int setupChunkListener(int *listenSd, int *listenPort) {
    (void)listenSd;
    (void)listenPort;
    return -1;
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
