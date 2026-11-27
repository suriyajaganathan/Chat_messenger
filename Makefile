CC = gcc
CFLAGS = -Wall -Wextra -O2 -pthread

.PHONY: all clean
all: server client console

server: server.c
	$(CC) $(CFLAGS) -o server server.c

client: client.c
	$(CC) $(CFLAGS) -o client client.c

console: console.c
	$(CC) $(CFLAGS) -o console console.c

clean:
	rm -f server client console
