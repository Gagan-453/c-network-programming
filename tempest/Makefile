CC = gcc
# older compilers (gcc < 14) only know -std=c2x
STD := $(shell $(CC) -std=c23 -x c -E /dev/null >/dev/null 2>&1 && echo c23 || echo c2x)
CFLAGS = -std=$(STD) -D_POSIX_C_SOURCE=200809L -D_XOPEN_SOURCE=700 \
         -Wall -Wextra -Werror -Wno-unused-parameter -g
LDLIBS =

SRCS = tempest_main.c send_recv.c helper.c

tempest: $(SRCS)
	$(CC) $(CFLAGS) -o tempest $(SRCS) $(LDLIBS)

clean:
	rm -f tempest

.PHONY: clean