Stand-in QNX headers, only so `tests/test_codelab.sh` can check that the
codelab's QNX programs compile cleanly (no typos, right types) on a PC. They
declare the QNX calls the codelab uses and nothing more; they are never
linked. The real headers come with the QNX SDP 8.0.
