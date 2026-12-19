CLANG ?= clang
WARN = -Wall -Wextra -Werror
CFLAGS ?= -O2 -g
all: build/lko build/probes.bpf.o
build:
	mkdir -p $@
build/probes.bpf.o: src/probes.bpf.c src/metrics.h | build
	$(CLANG) -O2 -g -target bpf -I/usr/include/$(shell $(CC) -dumpmachine) -Wall -Werror -c $< -o $@
build/lko: src/main.c src/metrics.h build/probes.bpf.o | build
	$(CC) $(CFLAGS) $(WARN) $< -o $@ -lbpf
build/lko-proc: src/main.c src/metrics.h | build
	$(CC) $(CFLAGS) $(WARN) -DPROC_ONLY $< -o $@
build/histogram: tests/histogram.c src/metrics.h | build
	$(CC) $(CFLAGS) $(WARN) $< -o $@
test: build/lko-proc build/histogram
	./build/histogram
	python3 -B -m unittest discover -s tests -v
clean:
	rm -rf build
.PHONY: all test clean
build/cost: tests/cost.c | build
	$(CC) $(CFLAGS) $(WARN) $< -o $@
vm: all build/cost build/contention
	bash scripts/vm.sh
.PHONY: vm

build/contention: tests/contention.c | build
	$(CC) $(CFLAGS) $(WARN) $< -o $@

.PHONY: module vm-driver
module: | build
	@test -n "$(KDIR)" || { echo "Set KDIR to the guest kernel build headers"; exit 2; }
	mkdir -p build/kmod
	cp kernel/Kbuild kernel/lko_dispatch.c build/kmod/
	$(MAKE) -C "$(KDIR)" M="$(CURDIR)/build/kmod" W=1 modules

vm-driver: all build/contention build/cost module
	DRIVER=build/kmod/lko_dispatch.ko bash scripts/vm.sh
