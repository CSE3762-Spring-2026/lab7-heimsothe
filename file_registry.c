/* ================================================================
 * file_registry.c - File Registry Linked List Implementation
 *
 * Author: Elijah Heimsoth
 * Date: 04-09-2026
 *
 * Data structure and functions for tracking file registrations
 * from multiple clients. Each file is identified by its SHA-256
 * hash, and stores a list of up to MAXPEERS clients (IP + port) 
 * that possess it.
 * ================================================================ */

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "file_registry.h"


/* ================================================================
 *                        INTERNAL HELPERS
 * ================================================================ */

/* ================================================================
 * findFileByHash():
 * Search the linked list for a node with a matching fullFileHash.
 *
 * Parameters:
 *  - head: pointer to the first node in the linked list
 *  - hash: the SHA-256 hash string to search for
 *
 * Returns: pointer to the matching node, or NULL if not found
 * 
 * ================================================================ */
static struct FileInfo *findFileByHash(struct FileInfo *head, const char *hash) {
    struct FileInfo *current = head;

    while (current != NULL) {
        /* Compare the full 64-character hash strings strcmp() returns 0
         * when strings are equal. */ 
        if (strcmp(current->fullFileHash, hash) == 0) {
            return current;  // Found match
        }

        // Move to the next node
        current = current->next;
    }

    return NULL;  // No match found
}


/* ================================================================
 * isClientRegistered():
 * Check if a client, identified by IP + port, is already registered 
 * in a FileInfo node's peer arrays.
 *
 * Parameters:
 *  - node: the FileInfo node to check
 *  - ip: client IP address string
 *  - port: client port number
 *
 * Returns: 1 if the client is already registered, 0 if not
 * 
 * ================================================================ */
static int isClientRegistered(struct FileInfo *node, const char *ip, int port) {
    for (int i = 0; i < node->numberOfPeers; i++) {
        /* Check both IP and port - a client is uniquely identified
         * by the (IP, port) pair from recvfrom(). */
        if (strcmp(node->peers[i].IP, ip) == 0 &&
            node->peers[i].Port == port) {
            return 1;  // Duplicate found
        }
    }

    return 0;  // Not registered
}


/* ================================================================
 * addPeerToFile():
 * Add a client's IP and port to an existing FileInfo node.
 * Checks for duplicates and MAXPEERS capacity before adding.
 *
 * Parameters:
 *  - node: the FileInfo node to add the client to
 *  - ip: client IP address string
 *  - port: client port number
 *
 * Returns: 0 on success, -1 if duplicate or MAXPEERS reached
 * 
 * ================================================================ */
static int addPeerToFile(struct FileInfo *node, const char *ip, int port) {
    // Check for duplicate, same client already registered
    if (isClientRegistered(node, ip, port)) {
        return -1;
    }

    // Check if capacity exceeds MAXPEERS
    if (node->numberOfPeers >= MAXPEERS) {
        printf("  -> MAXPEERS (%d) reached for file %s\n",
               MAXPEERS, node->filename);
        return -1;
    }

    /* ----------------------------------------------------------
     * Add the new client to the next available slot.
     * numberOfPeers == count and the index for the next insertion.
     * ---------------------------------------------------------- */
    strncpy(node->peers[node->numberOfPeers].IP, ip, INET_ADDRSTRLEN - 1);
    node->peers[node->numberOfPeers].IP[INET_ADDRSTRLEN - 1] = '\0';
    node->peers[node->numberOfPeers].Port = port;
    node->numberOfPeers++;

    return 0;  // Success
}


/* ================================================================
 * createFileInfo():
 * Allocates a new FileInfo node, initializes all fields, and
 * registers the first client.
 *
 * Parameters:
 *  - filename: the file's name
 *  - hash: the file's SHA-256 hash string
 *  - ip: first client's IP address string
 *  - port: first client's port number
 *
 * Returns: pointer to the new node, or NULL on malloc failure
 * 
 * ================================================================ */
static struct FileInfo *createFileInfo(const char *filename, const char *hash,
                                       int64_t fileSize,
                                       const char *ip, int port) {

    // Allocate memory for the new node
    struct FileInfo *node = malloc(sizeof(struct FileInfo));
    if (node == NULL) {
        perror("malloc");
        return NULL;
    }

    // Zero out the entire struct
    memset(node, 0, sizeof(struct FileInfo));

    // Copy the filename and hash into the node
    strncpy(node->filename, filename, sizeof(node->filename) - 1); // strncpy prevents buffer overflow
    node->filename[sizeof(node->filename) - 1] = '\0';

    strncpy(node->fullFileHash, hash, sizeof(node->fullFileHash) - 1);
    node->fullFileHash[sizeof(node->fullFileHash) - 1] = '\0';

    // Store the file size
    node->fileSize = fileSize;

    // Register the first client using addPeerToFile()
    addPeerToFile(node, ip, port);

    // Return the new node
    return node;
}


/* ================================================================
 * peerFromIPInfo():
 * Validate and extract one (IP, Port) peer from a queryResponse
 * IPInfo[i] object. On success, writes extracted values into *outIP
 * and *outPort and returns 1. On failure, logs a warning and returns
 * 0 (caller should skip this peer).
 *
 * A peer is valid when:
 *   - obj is an object with string "IP" (non-empty) and number "Port"
 *   - Port is in the range 1..65535
 * ================================================================ */
static int peerFromIPInfo(cJSON *ipInfoItem, int i, const char *filename,
                          const char **outIP, int *outPort) {
    if (!cJSON_IsObject(ipInfoItem)) {
        printf("Warning: queryResponse file '%s' IPInfo[%d] not an object\n",
               filename, i);
        return 0;
    }
    const char *ip = cJSON_GetStringValue(cJSON_GetObjectItem(ipInfoItem, "IP"));
    cJSON *portItem = cJSON_GetObjectItem(ipInfoItem, "Port");
    if (ip == NULL || ip[0] == '\0' || !cJSON_IsNumber(portItem)) {
        printf("Warning: queryResponse file '%s' IPInfo[%d] missing IP or Port\n",
               filename, i);
        return 0;
    }
    int port = (int)cJSON_GetNumberValue(portItem);
    if (port < 1 || port > 65535) {
        printf("Warning: queryResponse file '%s' IPInfo[%d] port out of range (%d)\n",
               filename, i, port);
        return 0;
    }
    *outIP = ip;
    *outPort = port;
    return 1;
}



/* ================================================================
 * registerFile():
 * Extracts fileName, fullFileHash, and fileSize from a parsed cJSON
 * object, finds or creates the FileInfo node, and adds the client as
 * a peer.
 *
 * Parameters:
 *  - head: pointer to pointer to the linked list head
 *  - fileObj: parsed cJSON object containing file metadata
 *  - clientIP: the sender's IP address string (from recvfrom)
 *  - clientPort: the sender's port number (from recvfrom)
 *
 * Returns: 0 on success, -1 on error (missing fields, malloc fail)
 * 
 * ================================================================ */
int registerFile(struct FileInfo **head, cJSON *fileObj,
                 const char *clientIP, int clientPort) {

    /* ----------------------------------------------------------
     * Step 1: Extract "fileName", "fullFileHash", and "fileSize"
     * from the JSON object.
     *
     * cJSON_GetObjectItem() returns the cJSON node for the given
     * key using a case insensitive match (accepts "filename" or 
     * "FileName").
     * 
     * cJSON_GetStringValue() then extracts the string value, 
     * returning NULL if the node isn't a string.
     * ---------------------------------------------------------- */
    cJSON *nameItem = cJSON_GetObjectItem(fileObj, "fileName");
    cJSON *hashItem = cJSON_GetObjectItem(fileObj, "fullFileHash");
    cJSON *sizeItem = cJSON_GetObjectItem(fileObj, "fileSize");

    const char *filename = cJSON_GetStringValue(nameItem);
    const char *hash     = cJSON_GetStringValue(hashItem);

    // Validate, every upload must have fileName, fullFileHash, and fileSize.
    if (filename == NULL || hash == NULL || !cJSON_IsNumber(sizeItem)) {
        printf("Error: JSON missing 'fileName', 'fullFileHash', or 'fileSize' field\n");
        return -1;
    }

    int64_t fileSize = (int64_t)cJSON_GetNumberValue(sizeItem);

    // Step 2: Search for an existing node with the same hash
    struct FileInfo *existing = findFileByHash(*head, hash);

    // File already registered, add client as a new peer.
    if (existing != NULL) {
        printf("  -> File '%s' already in registry, adding peer %s:%d\n",
               filename, clientIP, clientPort);
        addPeerToFile(existing, clientIP, clientPort);
        // Do NOT overwrite existing->fileSize. Same hash implies same bytes.
    }

    // New file, create a node and insert at the head of the linked list.
    else {
        printf("  -> Registering new file '%s' from %s:%d\n", filename,
               clientIP, clientPort);

        struct FileInfo *newNode = createFileInfo(filename, hash,
                                                  fileSize,
                                                  clientIP, clientPort);

        // Check if the node was created successfully
        if (newNode == NULL) {
            printf("Error: Failed to create FileInfo for '%s'\n", filename);
            return -1;
        }

        /* ------------------------------------------------------
         * On first upload of hash populate chunks[] from the
         * upload's chunk_hashes array. Subsequent uploads of
         * the same file/same hash only add a peer.
         * ------------------------------------------------------ */
        cJSON *chunksArr = cJSON_GetObjectItem(fileObj, "chunk_hashes");
        if (cJSON_IsArray(chunksArr)) {
            int n = cJSON_GetArraySize(chunksArr);
            if (n > MAXCHUNKS) {
                printf("Error: file '%s' has %d chunks, exceeds MAXCHUNKS (%d)\n",
                       filename, n, MAXCHUNKS);
                free(newNode);
                return -1;
            }
            for (int i = 0; i < n; i++) {
                cJSON *cm = cJSON_GetArrayItem(chunksArr, i);
                const char *cname = cJSON_GetStringValue(
                    cJSON_GetObjectItem(cm, "chunkName"));
                cJSON *csizeItem = cJSON_GetObjectItem(cm, "chunkSize");
                if (cname == NULL || !cJSON_IsNumber(csizeItem)) {
                    printf("Error: malformed chunk_hashes[%d] in upload of '%s'\n",
                           i, filename);
                    free(newNode);
                    return -1;
                }
                strncpy(newNode->chunks[i].chunkName, cname,
                        sizeof(newNode->chunks[i].chunkName) - 1);
                newNode->chunks[i].chunkName[
                    sizeof(newNode->chunks[i].chunkName) - 1] = '\0';
                newNode->chunks[i].chunkSize =
                    (int32_t)cJSON_GetNumberValue(csizeItem);
            }
            newNode->numberOfChunks = n;
        }

        // Insert at head of linked list
        newNode->next = *head;
        *head = newNode;
    }

    return 0;  // Success
}


/* ================================================================
 * registerFileFromQueryResponse():
 * Extracts filename, fileSize, fullFileHash, the IPInfo[] peer
 * objects, and the chunk_hashes[] objects. Merges one queryResponse
 * file entry into the aggregated registry, keyed by fullFileHash.
 *
 * Parameters:
 *  - head:    pointer to pointer to the linked list head
 *  - fileObj: parsed cJSON object with queryResponse-shape fields
 *
 * Returns:  1 if aggregated registry changed (new file node created or new
 *             peer added to an existing node),
 *           0 if the entry was valid but nothing changed (all peers already
 *             present, or skipped due to empty/malformed peer list),
 *          -1 on missing or malformed required fields.
 * ================================================================ */
int registerFileFromQueryResponse(struct FileInfo **head, cJSON *fileObj) {
    /* ----------------------------------------------------------
     * Step 1: Extract "fileName", "fullFileHash", and "fileSize"
     * from the JSON object.
     *
     * cJSON_GetObjectItem() returns the cJSON node for the given
     * key using a case insensitive match (accepts "filename" or 
     * "FileName").
     * 
     * cJSON_GetStringValue() then extracts the string value, 
     * returning NULL if the node isn't a string.
     * ---------------------------------------------------------- */
    cJSON *nameItem = cJSON_GetObjectItem(fileObj, "filename");
    cJSON *hashItem = cJSON_GetObjectItem(fileObj, "fullFileHash");
    cJSON *sizeItem = cJSON_GetObjectItem(fileObj, "fileSize");

    const char *filename = cJSON_GetStringValue(nameItem);
    const char *hash     = cJSON_GetStringValue(hashItem);

    if (filename == NULL || hash == NULL || !cJSON_IsNumber(sizeItem)) {
        printf("Error: queryResponse file missing 'filename', 'fullFileHash', or 'fileSize'\n");
        return -1;
    }

    int64_t fileSize = (int64_t)cJSON_GetNumberValue(sizeItem);

    // Step 2: Locate IPInfo array.
    cJSON *ipInfo = cJSON_GetObjectItem(fileObj, "IPInfo");
    if (!cJSON_IsArray(ipInfo)) {
        printf("Error: queryResponse file '%s' missing IPInfo[] array\n", filename);
        return -1;
    }
    int peerCount = cJSON_GetArraySize(ipInfo);

    // Step 3: Find or create the FileInfo node for this hash.
    struct FileInfo *node = findFileByHash(*head, hash);

    // New file, create a node and insert at the head of the linked list.
    if (node == NULL) {
        // An entry with no peers can't be downloaded from - skip it.
        if (peerCount == 0) {
            printf("Warning: queryResponse file '%s' has no peers, skipping\n",
                   filename);
            return 0;
        }

        // Extract and validate peer 0. If it's bad, skip the entire entry.
        const char *firstIP;
        int firstPort;
        if (!peerFromIPInfo(cJSON_GetArrayItem(ipInfo, 0), 0,
                            filename, &firstIP, &firstPort)) {
            printf("Warning: queryResponse file '%s' has malformed IPInfo[0], skipping\n",
                   filename);
            return 0;
        }

        // Create a new FileInfo node for this hash and add the first peer.
        node = createFileInfo(filename, hash, fileSize, firstIP, firstPort);
        if (node == NULL) {
            printf("Error: Failed to create FileInfo for '%s'\n", filename);
            return -1;
        }

        // Add remaining peers, skipping invalid ones.
        for (int i = 1; i < peerCount; i++) {
            const char *ip;
            int port;
            if (peerFromIPInfo(cJSON_GetArrayItem(ipInfo, i), i,
                               filename, &ip, &port)) {
                addPeerToFile(node, ip, port);
            }
        }

        // Step 4 (new node only): populate chunks[] from chunk_hashes.
        cJSON *chunksArr = cJSON_GetObjectItem(fileObj, "chunk_hashes");
        if (cJSON_IsArray(chunksArr)) {
            int n = cJSON_GetArraySize(chunksArr);
            if (n > MAXCHUNKS) {
                printf("Error: queryResponse file '%s' has %d chunks > MAXCHUNKS (%d)\n",
                       filename, n, MAXCHUNKS);
                free(node);
                return -1;
            }
            for (int i = 0; i < n; i++) {
                cJSON *cm = cJSON_GetArrayItem(chunksArr, i);
                const char *cname = cJSON_GetStringValue(
                    cJSON_GetObjectItem(cm, "chunkName"));
                cJSON *csizeItem = cJSON_GetObjectItem(cm, "chunkSize");
                if (cname == NULL || !cJSON_IsNumber(csizeItem)) {
                    printf("Warning: malformed chunk_hashes[%d] in queryResponse for '%s'\n",
                           i, filename);
                    continue;
                }
                strncpy(node->chunks[i].chunkName, cname,
                        sizeof(node->chunks[i].chunkName) - 1);
                node->chunks[i].chunkName[
                    sizeof(node->chunks[i].chunkName) - 1] = '\0';
                node->chunks[i].chunkSize =
                    (int32_t)cJSON_GetNumberValue(csizeItem);
            }
            node->numberOfChunks = n;
        }

        // Insert at head of linked list
        node->next = *head;
        *head = node;
        return 1;  // Created a new node = state changed.
    }

    // Existing node, merge valid peers
    else {
        // Flag whether addPeerToFile accepted any new peers (returned 0)
        int anyAdded = 0;
        for (int i = 0; i < peerCount; i++) {
            const char *ip;
            int port;
            if (peerFromIPInfo(cJSON_GetArrayItem(ipInfo, i), i,
                               filename, &ip, &port)) {
                // Try to add the peer to the node. Duplicate returns -1.
                if (addPeerToFile(node, ip, port) == 0) {
                    anyAdded = 1;
                }
            }
        }
        return anyAdded;
    }
}


/* ================================================================
 * freeFileRegistry():
 * Walks the linked list and frees every node, then sets *head = NULL.
 * Used on client exit.
 *
 * Parameters:
 *  - head: pointer to pointer to the linked list head
 * ================================================================ */
void freeFileRegistry(struct FileInfo **head) {
    struct FileInfo *current = *head;
    while (current != NULL) {
        struct FileInfo *next = current->next;
        free(current);
        current = next;
    }
    *head = NULL;
}


/* ================================================================
 * printFileList():
 * Prints the full file registry. For each file, prints the filename,
 * full SHA-256 hash, and all registered clients with their IP:port
 * pairs.
 *
 * Parameters:
 *  - head: pointer to the first node in the linked list
 *
 * ================================================================ */
void printFileList(struct FileInfo *head) {
    printf("\n================== FILE REGISTRY ==================\n");

    // Handle empty registry
    if (head == NULL) {
        printf("  (empty - no files registered)\n");
        printf("====================================================\n\n");
        return;
    }

    // Iterate through the linked list and print each file's information
    struct FileInfo *current = head;

    while (current != NULL) {
        printf("File: %s\n", current->filename);
        printf("Hash: %s\n", current->fullFileHash);
        printf("Chunks: %d\n", current->numberOfChunks);
        printf("Peers (%d):\n", current->numberOfPeers);

        // Print each registered client's IP:port
        for (int i = 0; i < current->numberOfPeers; i++) {
            printf("  %d. %s:%d\n",
                   i + 1,
                   current->peers[i].IP,
                   current->peers[i].Port);
        }

        current = current->next;

        // Blank line between entries (but not after the last one)
        if (current != NULL) {
            printf("\n");
        }
    }

    printf("====================================================\n\n");
}
