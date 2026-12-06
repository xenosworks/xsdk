# Thread-specific data destructors, newest key first (2026-12-06)

Found porting xqbittorrent (libtorrent 2.0): after its DHT had run, the console died as libtorrent's session was
destroyed or seconds after the title ended. Two runs that lived logged
`free: NtFreeVirtualMemory(release) failed: 0xC000009F`; logging the caller there
(`xqbittorrent-free-failure-traced.log`, resolved with addr2line) gave:

    __xsdk_heap_unmap <- free <- operator delete <- std::seed_seq::~seed_seq()
      <- libstdc++ atexit_thread.cc run() <- run_key_destructors <- end_created_thread <- thread_main

GCC's emulated TLS (libgcc/emutls.c) keeps a thread's `thread_local` storage under a key made when the first one is
touched; libstdc++ keeps the thread's `thread_local` destructors under a key made later, when the first such object
is constructed (libsupc++/atexit_thread.cc). `run_key_destructors` ran slots oldest first, so emutls freed the
storage and then `~seed_seq` ran on it, freeing a pointer read from freed memory: refused (0xC000009F), or, landing on
another region's base, releasing someone else's pages.

`run_key_destructors` now runs keys newest first (POSIX leaves the order open). xqbittorrent's three runs with the DHT
after it lived, with no `free:` line.

`xsdk_test.log`: 666 passed, 2 failed. New checks: "pthread: a thread's key destructors run newest key first", "a
thread_local's destructor runs as its thread ends, before its storage is freed". The two failures are the setup:
no `net_host.txt` beside the .xex (so the net checks didn't run), and the console's audio set to stereo, not 5.1.
