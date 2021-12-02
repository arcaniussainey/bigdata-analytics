CC = gcc
CFLAGS = -std=c99 -O2 -Wall -Wextra

sketch: sketch.c sketch.h main.c
	$(CC) $(CFLAGS) -o sketch sketch.c main.c -lm

events: sketch.c sketch.h events.c
	$(CC) $(CFLAGS) -o events sketch.c events.c -lm
