/* ================================================================
 * chunk_transfer.h - Peer-to-peer Chunk Transfer (TCP unicast)
 *
 * Author: Elijah Heimsoth
 * Date: 05-04-2026
 *
 * Public API for both halves of Lab 7's peer-to-peer chunk
 * pipeline:
 *   - Holder side:    setupChunkListener(), serveChunkRequest()
 *   - Retriever side: retrieveFile()
 *
 * Sits on top of file_registry.h (Peer, ChunkMeta, FileInfo) and
 * file_processing.h (computeSHA256, hashToHex).
 * ================================================================ */

#ifndef CHUNK_TRANSFER_H
#define CHUNK_TRANSFER_H

#include "file_registry.h"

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
int  setupChunkListener(int *listenSd, int *listenPort);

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
void serveChunkRequest(int listenSd, const char *chunksDir);

/* ================================================================
 * retrieveFile():
 * Prompt user for file choice from `aggregated`, run the full
 * sticky-with-fallback chunk pipeline, validate per-chunk and
 * full-file hashes, write new<filename> to cwd on success.
 *
 * Parameters:
 *   aggregated   - client's aggregated file registry
 *   myIP         - this client's IP (for self-peer rejection)
 *   myListenPort - this client's TCP listener port (also UDP-bound)
 *
 * Returns: 0 on success, -1 on any failure.
 * ================================================================ */
int  retrieveFile(struct FileInfo *aggregated, const char *myIP,
                  int myListenPort);

#endif /* CHUNK_TRANSFER_H */
