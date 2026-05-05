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


// Forward declarations for file-internal helpers.
static int promptFileChoice(struct FileInfo *aggregated);
static struct FileInfo *findFileByIndex(struct FileInfo *head, int index);
static int buildAvailPeers(struct FileInfo *target, const char *myIP, int myPort, int *availPeers, int *numAvail);
static int pullChunkFromPeer(const Peer *peer, const ChunkMeta *cm, unsigned char *outBuf);
static int validateChunkHash(const unsigned char *buf, size_t size, const char *expectedHash);
static int validateAndWriteFile(struct FileInfo *target, const unsigned char *fileBuf);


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
 * Prompt user for file choice from `aggregated`, run the chunk
 * pull pipeline, validate per-chunk and full-file hashes, write
 * new<filename> to cwd on success.
 *
 * Parameters:
 *   aggregated   - client's aggregated file registry
 *   myIP         - this client's IP (for self-peer rejection)
 *   myListenPort - this client's TCP listener port (also UDP-bound)
 *
 * Returns: 0 on success, -1 on any failure.
 * ================================================================ */
int retrieveFile(struct FileInfo *aggregated, const char *myIP, int myListenPort) {
    // Step 1: prompt for file choice.
    int idx = promptFileChoice(aggregated);
    if (idx < 0) return -1;

    struct FileInfo *target = findFileByIndex(aggregated, idx);
    if (target == NULL) {
        printf("Invalid choice %d.\n", idx);
        return -1;
    }

    // Step 2: filter peers, excluding self by (IP, Port) match.
    int availPeers[MAXPEERS];
    int numAvail = 0;
    buildAvailPeers(target, myIP, myListenPort, availPeers, &numAvail);
    if (numAvail == 0) {
        printf("You're the only one who has '%s'. "
               "Can't retrieve something from yourself.\n", target->filename);
        return -1;
    }

    // Step 3: allocate the in-memory output buffer.
    unsigned char *fileBuf = malloc((size_t)target->fileSize);
    if (fileBuf == NULL) { perror("malloc(fileBuf)"); return -1; }

    int64_t writeOffset = 0;
    int currentPeerSlot = 0;     // index into availPeers[]

    /* ----------------------------------------------------------
     * Step 4: chunk pull loop.
     * Stay on the current peer for as many chunks as it serves
     * cleanly. On any failure (connect refused, hash mismatch,
     * premature close), advance currentPeerSlot and retry the
     * same chunk from the next peer. currentPeerSlot only
     * advances - never resets.
     * ---------------------------------------------------------- */
    for (int c = 0; c < target->numberOfChunks; c++) {
        ChunkMeta *cm = &target->chunks[c];
        int success = 0;

        while (currentPeerSlot < numAvail) {
            Peer *peer = &target->peers[availPeers[currentPeerSlot]];
            printf("  [chunk %d/%d] %d bytes from %s:%d ... ",
                   c + 1, target->numberOfChunks, cm->chunkSize,
                   peer->IP, peer->Port);
            fflush(stdout);

            if (pullChunkFromPeer(peer, cm, fileBuf + writeOffset) == 0) {
                printf("OK\n");
                success = 1;
                break;
            }
            printf("FAILED. Switching peer.\n");
            currentPeerSlot++;
        }

        if (!success) {
            printf("  Retrieval failed: all peers exhausted at chunk %d/%d.\n",
                   c + 1, target->numberOfChunks);
            free(fileBuf);
            return -1;
        }
        writeOffset += cm->chunkSize;
    }

    // Step 5: validate full-file hash and write new<filename>.
    int rc = validateAndWriteFile(target, fileBuf);
    free(fileBuf);
    return rc;
}


/* ================================================================
 * promptFileChoice():
 * Prompt user for the 1-based file index from the aggregated table.
 *
 * Returns: parsed integer (1+) on success; -1 on EOF / empty input.
 * ================================================================ */
static int promptFileChoice(struct FileInfo *aggregated) {
    if (aggregated == NULL) {
        printf("No files known yet. Run a query first.\n");
        return -1;
    }
    printf("Enter file choice number: ");
    fflush(stdout);
    char line[64];
    if (fgets(line, sizeof(line), stdin) == NULL) return -1;
    return atoi(line);
}


/* ================================================================
 * findFileByIndex():
 * Walk the aggregated registry, return the node whose 1-based index
 * matches `index`. NULL if out of range.
 * ================================================================ */
static struct FileInfo *findFileByIndex(struct FileInfo *head, int index) {
    int i = 1;
    for (struct FileInfo *n = head; n != NULL; n = n->next, i++) {
        if (i == index) return n;
    }
    return NULL;
}


/* ================================================================
 * buildAvailPeers():
 * Walk target->peers[] and produce a list of indexes pointing at
 * peers that are NOT this client (self rejection by exact (IP, Port)
 * match).
 *
 * Returns: 0; *numAvail is 0 if target has no other peers.
 * ================================================================ */
static int buildAvailPeers(struct FileInfo *target, const char *myIP,
                           int myPort, int *availPeers, int *numAvail) {
    int n = 0;
    for (int i = 0; i < target->numberOfPeers; i++) {
        if (strcmp(target->peers[i].IP, myIP) == 0 &&
            target->peers[i].Port == myPort) {
            continue;
        }
        availPeers[n++] = i;
    }
    *numAvail = n;
    return 0;
}


/* ================================================================
 * validateChunkHash():
 * Hash `buf` (size bytes), hex-encode, compare with expectedHash.
 *
 * Returns: 0 if match, -1 if mismatch or hash failure.
 * ================================================================ */
static int validateChunkHash(const unsigned char *buf, size_t size,
                             const char *expectedHash) {
    unsigned char actual[SHA256_DIGEST_LENGTH];
    if (computeSHA256(buf, size, actual) != 0) return -1;
    char hex[SHA256_HEX_LENGTH];
    hashToHex(actual, hex);
    return (strcmp(hex, expectedHash) == 0) ? 0 : -1;
}


/* ================================================================
 * pullChunkFromPeer():
 * One TCP transaction:
 *   1. socket + connect to peer
 *   2. send getChunk JSON (in a send loop)
 *   3. recv exactly cm->chunkSize bytes (in a recv loop)
 *   4. validate per-chunk SHA-256 against cm->chunkName
 *   5. close connection
 *
 * Returns: 0 on success, -1 on any failure (caller advances peer).
 * ================================================================ */
static int pullChunkFromPeer(const Peer *peer, const ChunkMeta *cm,
                             unsigned char *outBuf) {
    int conn = socket(AF_INET, SOCK_STREAM, 0);
    if (conn < 0) { perror("socket"); return -1; }

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port   = htons(peer->Port);
    if (inet_pton(AF_INET, peer->IP, &addr.sin_addr) != 1) {
        close(conn);
        return -1;
    }
    if (connect(conn, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(conn);
        return -1;
    }

    // Build and send the getChunk JSON.
    cJSON *req = cJSON_CreateObject();
    cJSON_AddStringToObject(req, "requestType", "getChunk");
    cJSON_AddStringToObject(req, "chunkName",   cm->chunkName);
    char *s = cJSON_PrintUnformatted(req);
    size_t reqLen = strlen(s);

    size_t sent = 0;
    while (sent < reqLen) {
        ssize_t n = send(conn, s + sent, reqLen - sent, 0);
        if (n < 0) {
            cJSON_free(s); cJSON_Delete(req); close(conn);
            return -1;
        }
        sent += (size_t)n;
    }
    cJSON_free(s);
    cJSON_Delete(req);

    // Recv exactly chunkSize raw bytes (F1 framing).
    size_t got = 0;
    while (got < (size_t)cm->chunkSize) {
        ssize_t n = recv(conn, outBuf + got, cm->chunkSize - got, 0);
        if (n <= 0) { close(conn); return -1; }
        got += (size_t)n;
    }
    close(conn);

    // Validate per-chunk SHA-256.
    if (validateChunkHash(outBuf, cm->chunkSize, cm->chunkName) != 0) {
        return -1;
    }
    return 0;
}


/* ================================================================
 * validateAndWriteFile():
 * Compute the full-file SHA-256 over fileBuf. If it matches
 * target->fullFileHash, write fileBuf to ./new<filename> and report
 * success.
 *
 * Returns: 0 on success, -1 on any failure.
 * ================================================================ */
static int validateAndWriteFile(struct FileInfo *target,
                                const unsigned char *fileBuf) {
    unsigned char actual[SHA256_DIGEST_LENGTH];
    if (computeSHA256(fileBuf, target->fileSize, actual) != 0) return -1;
    char hex[SHA256_HEX_LENGTH];
    hashToHex(actual, hex);
    if (strcmp(hex, target->fullFileHash) != 0) {
        printf("  Full-file hash mismatch.\n"
               "    expected: %s\n    got:      %s\n",
               target->fullFileHash, hex);
        return -1;
    }

    char outName[200];
    snprintf(outName, sizeof(outName), "new%s", target->filename);

    FILE *fp = fopen(outName, "wb");
    if (fp == NULL) { perror("fopen output"); return -1; }
    size_t written = fwrite(fileBuf, 1, (size_t)target->fileSize, fp);
    fclose(fp);

    if (written != (size_t)target->fileSize) {
        printf("  Short write: expected %lld bytes, wrote %zu.\n",
               (long long)target->fileSize, written);
        unlink(outName);
        return -1;
    }

    printf("  Retrieved %s as %s (%lld bytes, hash verified).\n",
           target->filename, outName, (long long)target->fileSize);
    return 0;
}
