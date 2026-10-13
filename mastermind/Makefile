CC = gcc
STD := $(shell $(CC) -std=c23 -x c -E /dev/null >/dev/null 2>&1 && echo c23 || echo c2x)
CFLAGS = -std=$(STD) -D_POSIX_C_SOURCE=200809L -D_XOPEN_SOURCE=700 -D_DEFAULT_SOURCE -D_DARWIN_C_SOURCE \
         -Wall -Wextra -Werror -Wno-unused-parameter -g -Iinclude
LDLIBS =

SRCS = $(wildcard src/*.c)

mastermind: $(SRCS)
	$(CC) $(CFLAGS) -o mastermind $(SRCS) $(LDLIBS)

clean:
	rm -f mastermind

.PHONY: clean
