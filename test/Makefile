# Host tests for the terminal emulator: plain cc, no ESP-IDF.
CC     ?= cc
CFLAGS ?= -O1 -g -Wall -Wextra -fsanitize=address,undefined

out/test_term: test_term.c ../main/term.c ../main/font.c ../main/term.h ../main/font.h ../main/board.h
	@mkdir -p out
	$(CC) $(CFLAGS) -I../main -o $@ test_term.c ../main/term.c ../main/font.c

# Also leaves out/screen.pbm, a picture of the rendered demo screen.
all: out/test_term
	./out/test_term out/screen.pbm

.DEFAULT_GOAL := all
.PHONY: all clean
clean:
	rm -rf out
