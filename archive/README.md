# Hardware baseline • Build 7

Original NetBSD 11.1 amd64 MT7921U station kernel from [run 7](https://github.com/freecomputation/mt7921u/actions/runs/52951542260), commit `d814ae4fcb1677fec524ababfb684baa0d08ca27`. The station driver completed scanning, WPA2-CCMP negotiation and Internet ping tests on a physical NETGEAR A8000. Repeated disconnects occurred. This is an experimental rollback image. Keep /netbsd intact.

Extract once into a fresh directory with `xz -dk netbsd.mt7921u7.xz`. Check `cksum -q -a SHA256 netbsd.mt7921u7` against the following SHA-256 before using the image.

```
32db8c6ab914724b563e0b9ce843d94c1e6997a7c5ac32d1eebaa1d81ae8d534  netbsd.mt7921u7
```

The extracted image is 29641816 bytes. Use matching [firmware](../firmware/) and preserve the [original boot configuration](../TESTING.md). Boot the alternate image once with `boot netbsd.mt7921u7` after staging it as /netbsd.mt7921u7.

NetBSD is developed by The NetBSD Foundation, Inc. and its contributors. See the [NetBSD distribution](https://cdn.netbsd.org/pub/NetBSD/NetBSD-11.1/), [driver license](../LICENSE) and [source notices](../SOURCES.md).
