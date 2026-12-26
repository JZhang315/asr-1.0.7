# Boost 1.83.0, the parts used here

So that the servers can be built without a network and without installing Boost. These are headers only; nothing in here has
to be compiled first. Licence: `LICENSE_1_0.txt`.

| | |
| --- | --- |
| Taken from | `boost_1_83_0.tar.bz2` of [boost.org](https://archives.boost.io/release/1.83.0/source/), SHA-256 `6478edfe2f3305127cffe8caf73ea0176c53769f4bf1585be237eb30798c3b8e` |
| Contents | Asio, Beast, CRC and JSON, with everything they include on any platform |
| Changed | `boost/json/impl/monotonic_resource.ipp`: the fix for CVE-2026-136911, as in Ubuntu's `libboost1.83-dev` 1.83.0-2.1ubuntu3.3. The original release does not have it |

**Nobody updates this copy by itself.** Look for security fixes now and then, above all in Asio, Beast and JSON, which read what
strangers send.

## Another version, or more of Boost

With the release unpacked in `boost_1_83_0`, and `bcp` from Boost's tools (Ubuntu: `libboost1.83-tools-dev`):

```sh
mkdir fresh && bcp --boost=boost_1_83_0 boost/asio.hpp boost/asio/ssl.hpp boost/beast.hpp boost/beast/ssl.hpp \
  boost/beast/zlib.hpp boost/crc.hpp boost/json.hpp boost/json/src.hpp boost/version.hpp fresh
```

Replace the folder `boost` next to this file with `fresh/boost`; the rest of `fresh` is not needed. A header of Boost that the code
did not use before has to be added to this list. Then bring this file up to date, and run all tests.
