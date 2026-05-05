/* ================================================================
 * client.c - UDP Multicast Client for File Metadata Transmission
 *
 * Author: Elijah Heimsoth
 * Date: 04-10-2026
 *
 * Reads a directory of files, breaks each file into 500KB chunks,
 * computes SHA256 hashes for each chunk and the full file, then
 * stores chunks in a CHUNKS/ subdirectory, and sends each file's
 * JSON metadata as a separate UDP datagram to a multicast group.
 *
 * Usage: ./client <multicast_ip> <port> <directory_path>
 * Example: ./client 239.0.0.1 5000 ./input/AllFiles
 * ================================================================ */

// C library headers
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <inttypes.h>           // printing int64_t fileSize

// POSIX/system headers
#include <unistd.h>
#include <sys/stat.h>
#include <sys/select.h>         // fd_set, FD_ZERO, FD_SET, FD_ISSET, select
#include <dirent.h>

// Networking headers
#include <netinet/in.h>

// Project headers
#include "libs/cJSON.h"
#include "utils/utils.h"
#include "file_processing.h"
#include "file_registry.h"      // struct FileInfo, registerFileFromQueryResponse
#include "chunk_transfer.h"     // setupChunkListener, retrieveFile, serveChunkRequest

#define BUFFER_SIZE 65508


// Forward declarations
static int  uploadDirectory(int sd, const struct sockaddr_in *server_address,
                            const char *destIP, int destPort,
                            const char *dirPath, const char *chunksDir);
static int  sendQuery(int sd, const struct sockaddr_in *server_address);
static int  readMenuChoice(void);
static void printFileTable(struct FileInfo *head);
static void printMenu(void);
static int  handleIncomingResponse(int sd, struct FileInfo **aggregated);


/* ================================================================
 * main():
 * Orchestrator for Client
 *
 * Flow:
 *   Phase 1 setup and upload:
 *     1. Validate arguments (multicast IP, port, directory path)
 *     2. Open TCP listener (kernel-picked ephemeral port)
 *     3. Create UDP socket and set destination address
 *     4. Bind UDP socket to the same port as the TCP listener
 *     5. Discover self IP via connect-on-UDP probe
 *     6. Create CHUNKS/ subdirectory
 *     7. Upload file metadata for each file in the directory
 *   Phase 2 event loop:
 *     8. select() on stdin + socket, dispatch to menu handler or
 *        incoming queryResponse handler until user chooses exit
 *   Phase 3 cleanup:
 *     9. Free aggregated registry and close sockets
 * ================================================================ */
int main(int argc, char *argv[]) {
    int sd;                             // Socket descriptor
    struct sockaddr_in server_address;  // Server address
    int portNumber;                     // Port number
    char *dirPath;                      // Directory path
    int  tcpListenSd;                   // TCP listener socket (peer-to-peer)
    int  myListenPort;                  // assigned listener port
    char myIP[INET_ADDRSTRLEN];         // this client's IP (per server's view)

    printf("========================SETUP========================\n");

    /* ----------------------------------------------------------
     * Step 1: Validate arguments and set server IP address
     *
     * MODE_CLIENT expects: ./client <multicast_ip> <port> <dir>
     * ---------------------------------------------------------- */
    validateArguments(argc, argv, &server_address.sin_addr, &portNumber, &dirPath, MODE_CLIENT);

    /* ----------------------------------------------------------
     * Step 2: Open the TCP listener for incoming getChunk requests.
     * Kernel picks an ephemeral port; we read it back via
     * getsockname so we can later bind UDP to the same number.
     * ---------------------------------------------------------- */
    if (setupChunkListener(&tcpListenSd, &myListenPort) != 0) {
        printf("Error: Could not set up TCP listener\n");
        exit(1);
    }
    printf("TCP listener on port %d\n", myListenPort);

    /* ----------------------------------------------------------
     * Step 3: Create UDP socket
     * - does NOT bind: OS will assign an source port
     * ---------------------------------------------------------- */
    setupSocket(&sd, portNumber, &server_address, MODE_CLIENT);

    /* ----------------------------------------------------------
     * Step 4: Explicitly bind the UDP socket to the same port as
     * the TCP listener so the server's recvfrom-captured source
     * port equals myListenPort.
     * ---------------------------------------------------------- */
    if (bindClientPort(sd, myListenPort) != 0) {
        printf("Error: Could not bind UDP client port to %d\n", myListenPort);
        close(sd);
        close(tcpListenSd);
        exit(1);
    }

    // Print the destination IP and Port and Directory Path
    printf("Socket created, destination set to %s:%d\n", argv[1], portNumber);
    printf("Directory: %s\n", dirPath);

    /* ----------------------------------------------------------
     * Step 5: Discover the local IP the kernel would use to reach
     * the multicast group. Same IP the server will capture via
     * recvfrom on our uploads. Fatal at startup on failure -
     * if we can't route to the group, we can't run.
     * ---------------------------------------------------------- */
    if (discoverSelfIP(&server_address, myIP, sizeof(myIP)) != 0) {
        printf("Error: Could not determine local IP - check that your "
               "host has a route to the multicast group %s\n", argv[1]);
        close(sd);
        close(tcpListenSd);
        exit(1);
    }
    printf("Self IP: %s; listen port: %d\n", myIP, myListenPort);

    // Step 6: Create CHUNKS/ subdirectory inside the given directory
    char chunksDir[1024];
    snprintf(chunksDir, sizeof(chunksDir), "%s/CHUNKS", dirPath);

    // mkdir() returns -1 on error; EEXIST means it already exists (OK)
    if (mkdir(chunksDir, 0755) == -1 && errno != EEXIST) {
        perror("mkdir");
        printf("Error: Could not create CHUNKS directory: %s\n", chunksDir);
        close(sd);
        close(tcpListenSd);
        exit(1);
    }
    printf("CHUNKS directory: %s\n", chunksDir);

    printf("=====================================================\n\n");

    // Step 7: Upload metadata for each file in the directory to the multicast group
    if (uploadDirectory(sd, &server_address, argv[1], portNumber, dirPath, chunksDir) != 0) {
        close(sd);
        close(tcpListenSd);
        exit(1);
    }

    printf("All files processed and sent. Entering menu.\n");

    /* ----------------------------------------------------------
     * Step 8: Event loop
     *
     * select() blocks until user menu input (stdin) or the socket
     * receives a queryResponse from a server, then dispatch based
     * on which fd.
     * ---------------------------------------------------------- */
    struct FileInfo *aggregated = NULL;  // client-side aggregated registry

    printMenu();  // initial menu prompt

    while (1) {
        // Rebuild the fd_set every iteration and clear state
        fd_set fds;
        FD_ZERO(&fds);
        FD_SET(STDIN_FILENO, &fds);
        FD_SET(sd, &fds);
        FD_SET(tcpListenSd, &fds);
        int max = STDIN_FILENO;
        if (sd > max) max = sd;
        if (tcpListenSd > max) max = tcpListenSd;

        // NULL timeout: block indefinitely until at least one fd is readable.
        int rc = select(max + 1, &fds, NULL, NULL, NULL);
        if (rc < 0) {
            if (errno == EINTR) {
                continue; // interrupted by signal: just retry
            }
            else {
                perror("select");
                break; // error: exit the loop
            }
        }

        // Two independent if branches. A single select() can report both fds ready simultaneously.
        // Stdin branch: user typed a menu choice
        if (FD_ISSET(STDIN_FILENO, &fds)) {
            int choice = readMenuChoice();

            // choice == 1 (query): send a query to the server
            if (choice == 1) {
                // sendQuery failed if != 0: no response will come, print the menu.
                if (sendQuery(sd, &server_address) != 0) {
                    printFileTable(aggregated); // won't print if aggregated is NULL
                    printMenu();
                }

                /* ----------------------------------------------------------
                 * Aggregated list not empty from a previous query:
                 * Print the menu now so the user sees an immediate response
                 * to their input.
                 * 
                 * If an incoming datagram brings new data the socket branch
                 * will print again with the merged state. If all responses
                 * are redundant, this single print is the only feedback.
                 * ---------------------------------------------------------- */
                else if (aggregated != NULL) {
                    printFileTable(aggregated);
                    printMenu();
                }
                /* ----------------------------------------------------------
                 * else: first ever press (aggregated empty). Waiting for the
                 * first response. Handled by the socket branch. Do nothing.
                 * ---------------------------------------------------------- */
            }

            // choice == 2 (retrieve): placeholder until retrieveFile lands.
            else if (choice == 2) {
                printf("Retrieve not yet implemented.\n");
                printFileTable(aggregated);
                printMenu();
            }

            // explicit exit (3) or EOF / ^D (-2) (exit the loop)
            else if (choice == 3 || choice == -2) {
                break;
            }

            // choice == -1 (invalid input): reprompt.
            else {
                printFileTable(aggregated);
                printMenu();
            }
        }

        // Socket branch: a server replied with a queryResponse
        if (FD_ISSET(sd, &fds)) {
            /* ----------------------------------------------------------
             * Print the menu only when the datagram actually added new
             * state (new file or new peer). Redundant replies from
             * additional servers on the multicast group deliver the same
             * data and should not produce duplicate tables.
             * ---------------------------------------------------------- */
            if (handleIncomingResponse(sd, &aggregated) > 0) {
                printFileTable(aggregated);
                printMenu();
            }
        }

        // TCP listen branch: a peer is requesting a chunk from us.
        if (FD_ISSET(tcpListenSd, &fds)) {
            serveChunkRequest(tcpListenSd, chunksDir);
        }
    }


    // Step 9 cleanup: walk the aggregated list, free every node, and close the socket.
    freeFileRegistry(&aggregated);
    close(sd);
    close(tcpListenSd);

    printf("Exiting...\n");
    return 0;
}


/* ================================================================
 * uploadDirectory():
 * Iterates over files in `dirPath`, processes each with processFile()
 * (chunk + hash + store), and sends each file's JSON metadata as a UDP
 * datagram to the multicast group.
 *
 * Parameters:
 *  - sd:             UDP socket descriptor
 *  - server_address: destination (multicast group + port)
 *  - destIP:         multicast IP string
 *  - destPort:       destination port
 *  - dirPath:        directory to scan for files
 *  - chunksDir:      directory where chunks will be written
 *
 * Returns: 0 on success, -1 if the directory could not be opened.
 * ================================================================ */
static int uploadDirectory(int sd, const struct sockaddr_in *server_address,
                           const char *destIP, int destPort,
                           const char *dirPath, const char *chunksDir) {
    DIR *dir = opendir(dirPath);
    if (dir == NULL) {
        perror("opendir");
        printf("Error: Could not open directory: %s\n", dirPath);
        return -1;
    }

    // Process, serialize, send each file
    struct dirent *entry;
    while ((entry = readdir(dir)) != NULL) {
        // Skip "." and ".." directory entries
        if (strcmp(entry->d_name, ".") == 0 ||
            strcmp(entry->d_name, "..") == 0) {
            continue;
        }

        // Build full path to the file
        char filePath[1024];
        snprintf(filePath, sizeof(filePath), "%s/%s", dirPath, entry->d_name);

        // Check if this entry is a regular file using stat()
        struct stat entryStat;
        if (stat(filePath, &entryStat) == -1) {
            perror("stat");
            printf("Error: Could not stat file: %s, skipping\n", entry->d_name);
            continue;
        }
        if (!S_ISREG(entryStat.st_mode)) {
            continue; // Skip directories, symlinks, etc
        }

        printf("Processing: %s (%lld bytes)\n", entry->d_name, (long long)entryStat.st_size);

        // Step a: Process the file: chunk it, hash it, store chunks
        cJSON *fileObj = processFile(filePath, entry->d_name, chunksDir);
        if (fileObj == NULL) {
            printf("Warning: Failed to process %s, skipping\n", entry->d_name);
            continue;
        }

        // Step b: Serialize object to unformatted JSON string for sending
        char *jsonString = cJSON_PrintUnformatted(fileObj);
        if (jsonString == NULL) {
            printf("Error: cJSON_PrintUnformatted() failed for %s, skipping\n",
                   entry->d_name);
            cJSON_Delete(fileObj);
            continue;
        }

        // Step c: Send the JSON datagram via sendto()
        ssize_t bytesSent = sendto(sd, jsonString, strlen(jsonString), 0,
                                   (const struct sockaddr *)server_address,
                                   sizeof(*server_address));

        if (bytesSent == -1) {
            perror("sendto");
            printf("Error: Failed to send data for %s, skipping\n", entry->d_name);
        }

        // Step d: Print what was sent (formatted)
        char *formattedJson = cJSON_Print(fileObj);
        if (formattedJson != NULL) {
            printf("Sent to %s:%d:\n", destIP, destPort);
            printf("=====================================================\n");
            printf("%s\n", formattedJson);
            printf("=====================================================\n\n");
            cJSON_free(formattedJson);
        }

        // Step e: Cleanup and delay
        cJSON_free(jsonString);
        cJSON_Delete(fileObj);
        // usleep(500000);
    }

    closedir(dir);
    return 0;
}


/* ================================================================
 * sendQuery():
 * Sends a multicast `query` request to the configured group.
 * Servers on the group reply with a unicast `queryResponse`
 *
 * Parameters:
 *  - sd:             UDP socket descriptor
 *  - server_address: multicast destination (group + port)
 * ================================================================ */
static int sendQuery(int sd, const struct sockaddr_in *server_address) {
    // Step 1: Build the query object: {"requestType":"query"}
    cJSON *q = cJSON_CreateObject();
    if (q == NULL) {
        printf("Error: cJSON_CreateObject failed in sendQuery\n");
        return -1;
    }
    cJSON_AddStringToObject(q, "requestType", "query");

    // Step 2: Serialize to a compact JSON string
    char *s = cJSON_PrintUnformatted(q);
    if (s == NULL) {
        printf("Error: cJSON_PrintUnformatted failed in sendQuery\n");
        cJSON_Delete(q);
        return -1;
    }

    // Step 3: Multicast the query datagram
    ssize_t sent = sendto(sd, s, strlen(s), 0,
                          (const struct sockaddr *)server_address,
                          sizeof(*server_address));

    // Step 4: Cleanup printed string and cJSON tree
    cJSON_free(s);
    cJSON_Delete(q);

    if (sent == -1) {
        perror("sendto(query)");
        return -1;
    }
    return 0;
}


/* ================================================================
 * readMenuChoice():
 * Reads one line from stdin and interprets it as a menu choice.
 *
 * Returns:
 *    1   -> user entered "1" (query)
 *    2   -> user entered "2" (retrieve)
 *    3   -> user entered "3" (exit)
 *   -1   -> invalid input (empty line, non-"1"/"2"/"3" text)
 *   -2   -> EOF on stdin (Ctrl-D or closed stdin)
 * ================================================================ */
static int readMenuChoice(void) {
    // Step 1: Read one line (up to 63 chars + null terminator) from stdin.
    char line[64];
    if (fgets(line, sizeof(line), stdin) == NULL) {
        return -2;
    }

    /* ----------------------------------------------------------
     * Step 2: Strip the trailing newline that fgets preserves, if
     * present. Guarded by len > 0 so we never touch line[-1] on an
     * empty buffer.
     * ---------------------------------------------------------- */
    size_t len = strlen(line);
    if (len > 0 && line[len - 1] == '\n') {
        line[len - 1] = '\0';
    }

    // Step 3: Strict match. Anything other than "1", "2", or "3" is invalid.
    if (strcmp(line, "1") == 0) return 1;
    if (strcmp(line, "2") == 0) return 2;
    if (strcmp(line, "3") == 0) return 3;
    return -1;
}


/* ================================================================
 * printFileTable():
 * Prints the aggregated file list as a numbered table. No-op when
 * the list is empty so callers can invoke unconditionally.
 *
 * Parameters:
 *   head - aggregated FileInfo list (NULL = empty state, nothing printed)
 * ================================================================ */
static void printFileTable(struct FileInfo *head) {
    if (head == NULL) {
        return;
    }

    printf("\nFiles Available Across Servers:\n");

    const char *hr = "--------------------------------------------------------";
    printf("%s\n", hr);
    printf("Choice | File Name                  | Size     | Full Hash\n");
    printf("%s\n", hr);

    int choice = 1;
    for (struct FileInfo *n = head; n != NULL; n = n->next) {
        printf("%-6d | %-26s | %8" PRId64 " | %s\n",
               choice++, n->filename, n->fileSize, n->fullFileHash);
    }
    printf("\n");
}


/* ================================================================
 * printMenu():
 * Prints the menu options and the "> " prompt. Flushes stdout so
 * the prompt is visible without a trailing newline.
 * ================================================================ */
static void printMenu(void) {
    printf("Select an option:\n");
    printf("1. Request JSON of files from servers\n");
    printf("2. Retrieve a file\n");
    printf("3. Exit\n");
    printf("> ");
    fflush(stdout);
}


/* ================================================================
 * handleIncomingResponse():
 * Reads one UDP datagram from sd, expects a queryResponse, and
 * merges its files[] into the aggregated FileInfo registry. Silently
 * drops any datagram whose requestType is not "queryResponse".
 *
 * Parameters:
 *   sd         - socket descriptor (the same one we send on)
 *   aggregated - pointer to the head pointer of the client-side registry;
 *                double pointer because merging may create the first node
 *
 * Returns: 1 if the aggregated registry changed as a result of the
 * datagram (new file or new peer). 0 otherwise (empty datagram, all
 * duplicate data, or early drop on malformed input).
 * 
 * ================================================================ */
static int handleIncomingResponse(int sd, struct FileInfo **aggregated) {
    // Step 1: Receive a UDP datagram from the multicast group.
    char buf[BUFFER_SIZE];
    struct sockaddr_in from;
    socklen_t fromlen = sizeof(from);

    ssize_t n = recvfrom(sd, buf, sizeof(buf) - 1, 0,
                         (struct sockaddr *)&from, &fromlen);
    if (n < 0) {
        perror("recvfrom(queryResponse)");
        return 0;
    }
    buf[n] = '\0'; // Null terminate the buffer.

    // Step 2: Parse the raw bytes into a cJSON tree.
    cJSON *root = cJSON_Parse(buf);
    if (root == NULL) {
        printf("Error: Invalid JSON on client socket, dropping\n");
        return 0;
    }

    // Step 3: Validate requestType. Anything other than "queryResponse" is dropped.
    const char *reqType = cJSON_GetStringValue(
        cJSON_GetObjectItem(root, "requestType"));
    if (reqType == NULL || strcmp(reqType, "queryResponse") != 0) {
        cJSON_Delete(root);
        return 0;
    }

    // Step 4: Extract the files[] array.
    cJSON *files = cJSON_GetObjectItem(root, "files");
    if (!cJSON_IsArray(files)) {
        printf("Error: queryResponse missing 'files' array, dropping\n");
        cJSON_Delete(root);
        return 0;
    }

    // Step 5: Merge every file entry into the aggregated registry
    int changed = 0;
    int count   = cJSON_GetArraySize(files);
    for (int i = 0; i < count; i++) {
        cJSON *f = cJSON_GetArrayItem(files, i);
        
        /* ----------------------------------------------------------
         * 1 if the aggregated registry changed state
         * 0 if the entry was valid but nothing changed
         * ---------------------------------------------------------- */
        int r = registerFileFromQueryResponse(aggregated, f);
        if (r > 0) {
            changed = 1;
        }
        else if (r < 0) {
            printf("Warning: could not merge queryResponse file index %d\n", i);
        }
    }

    // Step 6: Free the parsed tree (children are freed recursively).
    cJSON_Delete(root);
    return changed;
}
