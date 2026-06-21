# Table Notes — Makefile
# SPDX-License-Identifier: MIT

CC      ?= cc
CFLAGS  ?= -O2 -Wall -Wextra -std=c11 -D_GNU_SOURCE
LDLIBS  := $(shell pkg-config --libs ncursesw 2>/dev/null || echo -lncursesw) -lm -lz
CPPFLAGS += $(shell pkg-config --cflags ncursesw 2>/dev/null)

BIN     := table-notes
SRCDIR  := src
OBJDIR  := build
SRCS    := $(wildcard $(SRCDIR)/*.c)
OBJS    := $(patsubst $(SRCDIR)/%.c,$(OBJDIR)/%.o,$(SRCS))

PREFIX  ?= /usr/local

.PHONY: all clean install uninstall run test

all: $(BIN)

$(BIN): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS) $(LDLIBS)

$(OBJDIR)/%.o: $(SRCDIR)/%.c | $(OBJDIR)
	$(CC) $(CFLAGS) $(CPPFLAGS) -c -o $@ $<

$(OBJDIR):
	mkdir -p $(OBJDIR)

run: $(BIN)
	./$(BIN)

test: $(OBJDIR)/test_io
	$(OBJDIR)/test_io

$(OBJDIR)/test_io: tests/test_io.c src/model.c src/io_csv.c src/io_ods.c src/io_export.c src/undo.c | $(OBJDIR)
	$(CC) $(CFLAGS) -Isrc -o $@ $^ -lm -lz

clean:
	rm -rf $(OBJDIR) $(BIN)

install: $(BIN)
	install -Dm755 $(BIN) $(DESTDIR)$(PREFIX)/bin/$(BIN)

uninstall:
	rm -f $(DESTDIR)$(PREFIX)/bin/$(BIN)
