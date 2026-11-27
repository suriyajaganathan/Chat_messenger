# SmartConnect – C Socket Programming Chat Messenger

Designed for Red Hat Enterprise Linux 8.10. This is a terminal-only TCP client/server application. It does not require Node.js, npm, a browser, or a graphical interface.

## Features
- Always-running centralized TCP server; multiple concurrent clients using pthreads.
- Username login and online-user listing.
- Private messages between online users.
- Permanent groups saved in `groups.db`.
- Add an online user to an existing group.
- Group messaging to connected group members.
- Private/group message history saved in `messages.log`.
- Linked lists for connected clients, messages, groups, and group members.
- Binary Search Tree (BST) for online username lookup.

## Compile requirements
Check GCC:
```bash
gcc --version
```
If unavailable, ask your server administrator to install the compiler/development tools. Do not change managed server packages without permission.

## Extract and compile
Transfer this ZIP to your server, then:
```bash
unzip SmartConnect_C_Socket.zip
cd SmartConnect_C_Socket
gcc -Wall -Wextra -O2 -pthread server.c -o server
gcc -Wall -Wextra -O2 -pthread client.c -o client
```
Alternatively, run `make` if GNU Make is installed.

## Start server
On one terminal:
```bash
./server
```
Default TCP port is 5050. Optional custom port:
```bash
./server 5050
```
Keep this terminal open.

## Connect clients
On the same computer, open additional terminals:
```bash
./client 127.0.0.1 5050 user_a
./client 127.0.0.1 5050 user_b
```
For other computers on the same LAN, use the server computer's IP:
```bash
hostname -I
./client SERVER_IP 5050 user_c
```
The server firewall must permit inbound TCP 5050. Ask the administrator before changing firewall rules.

## Commands
```text
/help
/users
/groups
/msg USERNAME message text
/group-create GROUPNAME
/group-add GROUPNAME USERNAME
/gmsg GROUPNAME message text
/history USERNAME
/ghistory GROUPNAME
/quit
```
User and group names may contain letters, digits, underscore and hyphen only. Names cannot contain spaces; message text can contain spaces.

## Suggested demonstration
1. Start server.
2. Connect two clients using distinct usernames.
3. Run `/users`.
4. Send `/msg user_b Hello from private chat`.
5. Create group: `/group-create project_team`.
6. Invite the other online user: `/group-add project_team user_b`.
7. Send `/gmsg project_team Hello group`.
8. View `/history user_b` and `/ghistory project_team`.
9. Stop server with Ctrl+C and restart. Group and message history remain available.

## Data structures
- Client linked list: tracks live clients.
- User BST: indexes online users by username for lookup.
- Message linked list: holds history in memory and appends to `messages.log`.
- Group linked list and member linked lists: represent groups and membership; `groups.db` persists them.

## Scope and limitations
- Educational prototype, not production-ready.
- Only one active connection per username.
- A new group member must be online when invited; saved membership remains after disconnect.
- Private messages require the recipient to be online. Offline delivery queue is not implemented.
- No password authentication, TLS, end-to-end encryption, file sharing, audio/video calling, or advanced access controls. Do not send confidential information.
- TCP provides reliable ordered byte-stream transport. This program uses a simple newline-delimited command protocol for demonstration.
- For deployment beyond a trusted classroom LAN, add authenticated accounts, TLS, stronger framing, rate limiting, input validation, safe persistence, and administrator-managed firewall rules.
