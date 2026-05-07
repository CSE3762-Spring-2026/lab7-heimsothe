# Lab 7 - Distributed File Retrieval with Peer-to-Peer Chunk Transfer

- **Author:** Elijah Heimsoth
- **Course:** Network Programming 3762
- **Date:** 05-06-2026

## Overview

A distributed peer-to-peer file retrieval system. Each client chunks its files, SHA-256 hashes them, and registers the metadata with a multicast server. The server acts as a pure directory, no chunk bytes ever flow through it. To retrieve a file, a client queries the server for the list of peers that hold each chunk, opens direct TCP connections to those peers, pulls each chunk, validates it against its per-chunk hash, reassembles the file in memory, validates the result against the full-file hash, and writes it to `./new<filename>`.

## Building

### Linux

```bash
make            # Build both client and server
make client     # Build only the client
make server     # Build only the server
make clean      # Remove compiled binaries
```

### macOS

```bash
make -f makefile-mac            # Build both client and server
make client -f makefile-mac     # Build only the client
make server -f makefile-mac     # Build only the server
make clean -f makefile-mac      # Remove compiled binaries
```

## Running

### 1. Start the server

```bash
./server <multicast_ip> <port>
```

Example:

```bash
./server 239.0.0.1 5000
```

- `multicast_ip` must be in the multicast range: 224.0.0.0 - 239.255.255.255
- `port` must be between 0 and 65535

The server joins the specified multicast group and runs continuously until interrupted with Ctrl+C. It answers every `query` it hears with a unicast `queryResponse` containing every file it knows about, including the per-chunk info and the `IPInfo` of every peer that holds it.

### 2. Start the clients

```bash
./client <multicast_ip> <port> <directory_path>
```

Example:

```bash
./client 239.0.0.1 5000 ./input/AllFiles
```

- `multicast_ip` must be in the multicast range: 224.0.0.0 - 239.255.255.255
- `port` must be between 0 and 65535
- `directory_path` must be an existing directory containing files to process

## Client Menu

```
Select an option:
1. Request JSON of files from servers
2. Retrieve a file
3. Exit
> 
```

- **Option 1 (query)**: multicasts a `query` and merges every `queryResponse` into the client's aggregated registry, keyed by `fullFileHash`. Multiple servers can answer; duplicates are deduplicated. The aggregated table is reprinted only when a datagram actually adds new state (new file or new peer).
- **Option 2 (retrieve)**: prompts for a file's choice number from the table, filters the file's `IPInfo` list to exclude this client (exact `(IP, Port)` match), pulls every chunk in order from the surviving peers via TCP `getChunk`, validates each chunk's SHA-256 against `chunkName`, then validates the reassembled file's SHA-256 against `fullFileHash` and the byte count against `fileSize`. On success the file is written to `./new<filename>` in the current working directory.
- **Option 3 (exit)**: clean shutdown.

## JSON Structures

### `upload` (client → server, **UDP multicast**)

```json
{
    "requestType":    "upload",
    "filename":       "Agora.jpeg",
    "fileSize":       2674338,
    "numberOfChunks": 6,
    "chunk_hashes": [
        { "chunkName": "c9fa0fbd...", "chunkSize": 512000 },
        { "chunkName": "11329995...", "chunkSize": 512000 },
        { "chunkName": "...",         "chunkSize": 114338 }
    ],
    "fullFileHash":   "e416f5cb..."
}
```

### `query` (client → server, **UDP multicast**)

```json
{ "requestType": "query" }
```

### `queryResponse` (server → client, **UDP unicast**)

```json
{
    "requestType": "queryResponse",
    "files": [{
        "filename":       "Agora.jpeg",
        "fileSize":       2674338,
        "fullFileHash":   "e416f5cb...",
        "IPInfo": [
            { "IP": "10.65.100.7",  "Port": 47344 },
            { "IP": "10.65.100.16", "Port": 41470 }
        ],
        "numberOfPeers":  2,
        "numberOfChunks": 6,
        "chunk_hashes": [
            { "chunkName": "c9fa0fbd...", "chunkSize": 512000 },
            { "chunkName": "11329995...", "chunkSize": 512000 },
            { "chunkName": "...",         "chunkSize": 114338 }
        ]
    }]
}
```

### `getChunk` (client → client, **TCP unicast**)

```json
{
    "requestType": "getChunk",
    "chunkName":   "38990317f5a1091fceb3028837df902d7da135ef47e3a582b9c6af7762af4658"
}
```

## Example Output

### Client (retriever w/ no copy of `Agora.jpeg`)

```
========================SETUP========================
TCP listener on port 47344
Socket created, destination set to 239.0.0.1:5000
Directory: ./input/TwoFiles
Self IP: 10.65.100.16; listen port: 47344
CHUNKS directory: ./input/TwoFiles/CHUNKS
=====================================================

Processing: AngkorWat.jpeg (2102451 bytes)
Sent to 239.0.0.1:5000:
=====================================================
{ "requestType": "upload", "filename": "AngkorWat.jpeg", ... }
=====================================================

All files processed and sent. Entering menu.
Select an option:
1. Request JSON of files from servers
2. Retrieve a file
3. Exit
> 1

Files Available Across Servers:
--------------------------------------------------------
Choice | File Name                  | Size     | Full Hash
--------------------------------------------------------
1      | Agora.jpeg                 |  2674338 | e416f5cb...
2      | AngkorWat.jpeg             |  2102451 | 9d2a17fe...
--------------------------------------------------------

> 2
Enter file choice number: 1
  [chunk 1/6] 512000 bytes from 10.65.100.7:41470 ... OK
  [chunk 2/6] 512000 bytes from 10.65.100.7:41470 ... OK
  [chunk 3/6] 512000 bytes from 10.65.100.7:41470 ... OK
  [chunk 4/6] 512000 bytes from 10.65.100.7:41470 ... OK
  [chunk 5/6] 512000 bytes from 10.65.100.7:41470 ... OK
  [chunk 6/6] 114338 bytes from 10.65.100.7:41470 ... OK
  Retrieved Agora.jpeg as newAgora.jpeg (2674338 bytes, hash verified).
```

### Client (holder has `Agora.jpeg`, peer for the retriever)

```
> 1                               # already queried earlier; menu is idle
  -> getChunk c9fa0fbdaa9af9f8... from 10.65.100.16:47344
  -> getChunk 1132999528efba7c... from 10.65.100.16:47344
  -> getChunk a7c1f3b94d20e14e... from 10.65.100.16:47344
  -> getChunk 6e8b22d913ff0aa1... from 10.65.100.16:47344
  -> getChunk 4d05cbe277fa9eb3... from 10.65.100.16:47344
  -> getChunk 38990317f5a10918... from 10.65.100.16:47344
```

### Server

```
========================SETUP========================
Socket created, joined multicast group 239.0.0.1 on port 5000...
=====================================================
Listening for incoming JSON data...

Received from 10.65.100.7:41470
=====================================================
{ "requestType": "upload", "filename": "Agora.jpeg", ... }
  -> Registering new file 'Agora.jpeg' from 10.65.100.7:41470

Received from 10.65.100.16:47344
=====================================================
{ "requestType": "query" }
  -> Received query from 10.65.100.16:47344
  -> Sent queryResponse (637 bytes)
```

### Self-peer rejection

If the chosen file's only peer is the requester itself, the retrieve aborts:

```
> 2
Enter file choice number: 2
You're the only one who has 'AngkorWat.jpeg'. Can't retrieve something from yourself.
```

## Data Structures

### `Peer` (mirrors one `IPInfo[i]` object)

```c
typedef struct {
    char IP[INET_ADDRSTRLEN];
    int  Port;
} Peer;
```

### `ChunkMeta` (mirrors one `chunk_hashes[i]` object)

```c
typedef struct {
    char    chunkName[65];   // 64 hex chars + null terminator
    int32_t chunkSize;       // bytes
} ChunkMeta;
```

`chunkName` doubles as the chunk's filename on disk under `CHUNKS/` on the holder side.

### `FileInfo` (linked-list node)

```c
#define MAXPEERS  100
#define MAXCHUNKS 1024     // caps individual file size at ~500 MiB

struct FileInfo {
    char       filename[100];
    char       fullFileHash[65];
    int64_t    fileSize;

    Peer       peers[MAXPEERS];
    int        numberOfPeers;

    ChunkMeta  chunks[MAXCHUNKS];
    int        numberOfChunks;

    struct FileInfo *next;
};
```

`fullFileHash` is the unique key. `registerFile` and `registerFileFromQueryResponse` both deduplicate on it.

## Files


| File                                      | Description                                                                                                                                                                                                                                                    |
| ----------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| `client.c`                                | UDP multicast client: uploads file metadata, runs the `select()` event loop over stdin + UDP + TCP-listen, drives the menu, aggregates `queryResponse` datagrams, dispatches to `retrieveFile` and `serveChunkRequest`.                                        |
| `server.c`                                | UDP multicast server: receives uploads, dispatches on `requestType`, answers queries with a unicast `queryResponse` carrying the new `IPInfo` + `chunk_hashes` shapes. Server never holds or forwards chunk bytes.                                             |
| `chunk_transfer.c` / `chunk_transfer.h`   | **NEW for Lab 7.** Peer-to-peer chunk pipeline. Holder side: `setupChunkListener`, `serveChunkRequest`. Retriever side: `retrieveFile` plus internal helpers (`buildAvailPeers`, `pullChunkFromPeer`, `validateChunkHash`, `validateAndWriteFile`).            |
| `file_registry.c` / `file_registry.h`     | `Peer`, `ChunkMeta`, and `FileInfo` linked-list types. Public API: `registerFile`, `registerFileFromQueryResponse`, `freeFileRegistry`, `printFileList`. Statics: `findFileByHash`, `isClientRegistered`, `addPeerToFile`, `createFileInfo`, `peerFromIPInfo`. |
| `file_processing.c` / `file_processing.h` | File chunking (500 KB) and SHA-256 hashing via OpenSSL EVP. Emits the `upload` cJSON with `chunk_hashes` as `{chunkName, chunkSize}` objects. Also exports `computeSHA256` / `hashToHex` for the chunk-validation path on the retriever.                       |
| `utils/utils.c` / `utils/utils.h`         | Shared helpers: `validateArguments`, `setupSocket`, plus Lab-7 additions `bindClientPort` (UDP-bind to a chosen port) and `discoverSelfIP` (connect-on-UDP route-lookup trick).                                                                                |
| `libs/cJSON.c` / `libs/cJSON.h`           | Third-party cJSON parser / printer. Unchanged.                                                                                                                                                                                                                 |
| `makefile`                                | Linux build. Compiles `chunk_transfer.c` into the client.                                                                                                                                                                                                      |
| `makefile-mac`                            | macOS build (Homebrew OpenSSL include / lib paths). Compiles `chunk_transfer.c` into the client.                                                                                                                                                               |
| `input/AllFiles/`                         | Test data: 12 sample image files.                                                                                                                                                                                                                              |
| `input/OneFile/`                          | Test data: a single file (`Agora.jpeg`).                                                                                                                                                                                                                       |
| `input/TwoFiles/`                         | Test data: two files (`Agora.jpeg`, `AngkorWat.jpeg`).                                                                                                                                                                                                         |


