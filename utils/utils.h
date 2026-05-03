/* ================================================================
 * utils.h - Shared Utility Functions
 *
 * Author: Elijah Heimsoth
 * Date: 04-10-2026
 *
 * Common functions used by both client and server programs.
 * 
 * Functions:
 *   validateArguments() - CLI argument validation
 *   setupSocket()       - UDP socket creation and configuration
 * ================================================================ */

#ifndef UTILS_H
#define UTILS_H

#include <netinet/in.h>

/* ================================================================
 * ProgramMode enum:
 * Specifies the program mode for shared functions.
 * ================================================================ */
typedef enum {
    MODE_CLIENT,
    MODE_SERVER
} ProgramMode;


/* ================================================================
 * validateArguments():
 * Validates command-line arguments for multicast client/server programs.
 * 
 * MODE_SERVER expects: ./server <multicast_ip> <port>
 * MODE_CLIENT expects: ./client <multicast_ip> <port> <dir>
 *
 * Checks:
 *  1. Argument count (program name, IP, port, directory path (CLIENT Only))
 *  2. IPv4 address format using inet_pton()
 *  3. Multicast range check (first octet must be 224-239)
 *  4. Port is numeric (all digits) and in valid range (0-65535)
 *  5. Directory path exists and is a directory (CLIENT only)
 *
 * On any validation failure, prints a descriptive error and exits.
 * On success, the parsed IP is stored in *addr, port in *port,
 * and the directory path in *dirPath (NULL for MODE_SERVER).
 * ================================================================ */
void validateArguments(int argc, char *argv[], struct in_addr *addr,
                       int *port, char **dirPath, ProgramMode mode);


/* ================================================================
 * setupSocket():
 * Create and configure a UDP socket
 *
 * Behavior depends on mode:
 *  MODE_CLIENT: Creates socket, sets sin_family and sin_port.
 *               Does NOT set sin_addr (caller sets via inet_pton).
 *               Does NOT bind (OS assigns ephemeral port on sendto).
 *
 *  MODE_SERVER: Creates socket, sets SO_REUSEADDR and SO_REUSEPORT,
 *               sets sin_family, sin_port, sin_addr to INADDR_ANY,
 *               then binds to the address.
 * ================================================================ */
void setupSocket(int *sd, int port, struct sockaddr_in *address, ProgramMode mode);


/* ================================================================
 * bindClientPort():
 * Explicitly bind a UDP socket (e.g., the client's send/recv socket)
 * to a chosen local port. Used so the UDP source port the server
 * captures via recvfrom equals the client's TCP listen port.
 *
 * Parameters:
 *   sd   - UDP socket descriptor to bind
 *   port - desired local port (host byte order)
 *
 * Returns: 0 on success, -1 on error (perror printed).
 * ================================================================ */
int bindClientPort(int sd, int port);


/* ================================================================
 * discoverSelfIP():
 * Determine this client's local IP as the kernel would route to
 * the given destination (e.g. the multicast group address).
 *
 * Uses the connect()-on-UDP: connect() doesn't send a packet.
 * It consults the routing table and stamps the chosen local
 * interface IP onto the socket. getsockname then reports it.
 *
 * The IP returned matches the IP the server captures via recvfrom
 * on uploads, because both code paths consult the same routing
 * table for the same destination.
 *
 * Parameters:
 *   server - destination address (typically the multicast group)
 *   outIP  - buffer to receive the IP string
 *   outLen - sizeof outIP (must be >= INET_ADDRSTRLEN)
 *
 * Returns: 0 on success, -1 on error (perror printed).
 * ================================================================ */
int discoverSelfIP(struct sockaddr_in *server, char *outIP, size_t outLen);


#endif /* UTILS_H */
