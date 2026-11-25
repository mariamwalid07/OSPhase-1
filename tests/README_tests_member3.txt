TESTS FOR MEMBER 3 (preemptive HPF, resources, priority inheritance, bonus aging)
================================================================================
Same layout as the Member 2 tests, plus resources.txt in every folder.
input.txt holds only the algorithm number (3 = HPF, 4 = HPF with aging).

Run (from the project folder, after "make build"):
  bash tests/run_tests.sh 13      only test 13
  bash tests/run_tests.sh 2       tests 20-23

How the expected files were produced: tests 13 and 14 are the examples of the project document.
The others were computed with an independent model written from the document text (not from
hpf.c / scheduler.c); that model reproduces all the document's HPF, aging and Part V examples
exactly. If a test FAILS, check the log line by line against the rules before changing code OR the
expected file.

  13 hpf_pdf_example                 document example: inversion, inheritance, hand-over
  14 hpf_aging_pdf_example           document example: aged p2 preempts p1 with no arrival
  15 hpf_preempt_and_ties            equal priority never preempts; same arrival+priority -> smaller ID
  16 hpf_inheritance_blocks_medium   holder inherits and runs BEFORE a medium-priority process
  17 hpf_multiple_waiters            holder inherits 6, then 3, then 1; hand-over by priority, then ID
  18 hpf_release_then_capture        release of x and capture of y in the same second (release first)
  19 hpf_aging_starvation_alg4       aging preempts although nothing arrived
  20 hpf_starvation_alg3_baseline    same input as 19, plain HPF (for the report)
  21 hpf_aging_blocked_no_aging      a Blocked process does not age; counter restarts when it becomes Ready
  22 hpf_aging_benchmark_alg4        3 long jobs + 2 short low-priority jobs, with aging (for the report)
  23 hpf_aging_benchmark_alg3        same input as 22, plain HPF (for the report)

Arrivals in these tests never fall inside a context switch where the result would depend on an
interpretation the document does not state (see the open question in the report notes).
