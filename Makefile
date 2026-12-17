CC = gcc
CFLAGS = -Wall
OBJS = gfx.o levels.o moves.o solver.o

all:	cangkufan

cangkufan:	$(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS) `pkg-config --libs gtk4`

clean:
	rm -f *.o
	rm -f cangkufan

.c.o:
	$(CC) $(CFLAGS) -c `pkg-config --cflags gtk4` $<

gfx.o:		gfx.c sokoban.h
moves.o: moves.c sokoban.h
levels.o:	levels.c sokoban.h
solver.o:	solver.c sokoban.h
