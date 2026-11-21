TESTS FOR MEMBER 2 (SJF, Round Robin, Ready Queue)
==================================================
Every test folder contains:
  processes.txt   the input file
  input.txt       what is typed at the prompts (algorithm, then quantum and context switch for RR)
  expected.log    expected scheduler.log, worked out BY HAND from the project rules
  expected.perf   expected scheduler.perf (computed from expected.log with the project formulas)
  description.txt what the test checks

How to run (from the project folder, after "make build"):
  bash tests/run_tests.sh          all 12 tests (about 3 minutes, the clock ticks in real seconds)
  bash tests/run_tests.sh 11       only the test whose folder starts with 11

Output: PASS or FAIL per test. After a FAIL, compare by hand:
  diff <(grep -v '^#' scheduler.log) tests/NAME/expected.log

Tests
  01 sjf_pdf_example                   SJF example from the project document
  02 rr_pdf_example                    RR example from the project document
  03 sjf_different_arrivals            only already-arrived jobs compete; late arrival waits
  04 sjf_ties_same_arrival             equal runtime + equal arrival -> smaller ID
  05 sjf_tie_by_arrival                equal runtime -> earlier arrival wins even with bigger ID
  06 rr_quantum1                       small quantum, constant alternation
  07 rr_quantum5                       large quantum, nobody is stopped
  08 rr_finish_exactly_at_quantum      finishing at quantum end = finished, not stopped
  09 rr_single_process                 one process only: no stop, no switch
  10 rr_empty_queue_at_expiry          quantum ends with empty queue: silent new quantum
  11 rr_arrival_during_context_switch  new arrival queues BEHIND the stopped process
  12 rr_arrival_at_quantum_expiry      arrival at the same second as expiry is queued first
