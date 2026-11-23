# First-slice pipeline tests

Run from the repository root with GCC or Clang and CMake:

```sh
cmake -S MLFQ/tests -B MLFQ/tests/build
cmake --build MLFQ/tests/build
ctest --test-dir MLFQ/tests/build --output-on-failure
```

The tests also run as part of the root CMake project:

```sh
cmake -S . -B build
cmake --build build
ctest --test-dir build --output-on-failure
```

The standalone commands keep all test build outputs inside this folder.
The test executable uses the production headers without modifying them.

Ten cases cover:

- A long CPU burst executes one 100 ms slice through `operator()` and records progress.
- A short burst stops when finished and cannot consume more CPU on another call.
- Zero CPU budget and an I/O-only task behave correctly.
- A move-only task wrapper executes on a worker rather than the submitting thread.
- A pool drains 80 submissions exactly once, exceeding its queue capacity of 30.
- Shutdown wakes an idle worker before manager destruction; repeated calls are safe.
- Shutdown returns while a task is still running, drains accepted work, and
  rejects new submissions. Destruction joins the workers.
- Shutdown wakes a submitter blocked on a full queue and rejects its submission
  before a worker frees queue space.
- MLFQ assigns the first quantum, enqueues at priority zero, dispatches through
  its owned manager, and waits for that manager's work during destruction.
- MLFQ can dispatch a task submitted after its run thread starts.

## Test access and limits

The executable alone uses `-fno-access-control` to inspect private state and
request shutdown under the scheduler's mutex. This is necessary because there
is currently no public MLFQ shutdown or completion API. The manager shutdown
tests call its public `shutdown()` method. Production visibility and
behavior remain unchanged. The tests use the actual headers and worker threads.

The integration test uses elapsed time as evidence of worker execution because
the submitted task is not returned. It checks at least 100 ms and less than
1500 ms for a 2000 ms burst; it does not demand exact quantum timing. Severe
machine load or instrumentation can cause timing failures. The task and worker
tests separately inspect recorded CPU progress.

I/O-only selection is deterministic. Tests do not make assertions about random
CPU/I/O choices or run concurrent random I/O-duration generation. They do not
cover actual I/O execution, task return, requeueing, demotion, or priority boosts.
