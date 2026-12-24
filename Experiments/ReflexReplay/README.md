# Reflex replay publication test

`RequestTest.cpp` is a portable C++17 test of the injected DLL's tagged
request copy, independent of Streamline and Windows. From the repository root
on Linux:

```sh
c++ -std=c++17 -O2 -pthread Experiments/ReflexReplay/RequestTest.cpp -o /tmp/reflex-replay-test
/tmp/reflex-replay-test
```

The test covers initial/unavailable/superseded requests, successful replay
after an unavailable request, and concurrent publication with distinct serials.
An incoherent or superseded request may be declined; a successful read must
contain only fields belonging to the requested serial. This tests publication,
not Streamline or driver thread safety. Test real Force Apply calls separately
with matching Controller and injected DLL builds.
