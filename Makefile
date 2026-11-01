CC := gcc

# To eliminate debugging messages use -DNDEBUG
CFLAGS := -O0 -std=gnu11 -Wall -Werror -Wno-unused-parameter -Werror=vla -g \
	  -D_FILE_OFFSET_BITS=64 -DFUSE_USE_VERSION=26 -D_GNU_SOURCE
CPPFLAGS := `pkg-config --cflags glib-2.0`
LDFLAGS :=`pkg-config --libs glib-2.0` -lfuse

export CC
export CFLAGS
export CPPFLAGS
export LDFLAGS


HEADERS := $(wildcard *.h)
# Excluimos restore.c y audit_reader.c de los objetos de FUSE
SOURCES := $(filter-out restore.c audit_reader.c, $(wildcard *.c))
OBJECTS=$(SOURCES:.c=.o)
TARGET := fat-fuse

# Agregamos los nuevos ejecutables a la regla principal
all: $(TARGET) restore audit_reader

$(TARGET): $(OBJECTS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

# Regla independiente para compilar restore
restore: restore.c
	$(CC) $(CFLAGS) -o $@ $<

# Regla independiente para compilar audit_reader
audit_reader: tools/audit_reader.c
	$(CC) $(CFLAGS) -o $@ $<

test-ht: hierarchy_tree.o
	make -C tests test_ht

test-ft:
	make -C tests test_ft

test-ops: $(TARGET)
	make -C tests test_ops

test: test-ht test-ft test-ops

clean:
	rm -f $(TARGET) $(OBJECTS) tags cscope*
	make -C tests clean

.PHONY: clean test test-ht test-ft test-ops
