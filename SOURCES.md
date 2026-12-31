# Source notes

This project implements a native NetBSD interface driver. The Linux and OpenBSD references describe the controller and its firmware protocol. The driver does not link either operating system's code or require a Linux compatibility environment.

* [NetBSD netbsd-11](https://github.com/NetBSD/src/tree/76e719e3c6d2633dd7599ee8ffcbe1e5197bc759/sys) provided the header snapshot for the local translation-unit build. USB autoconfiguration follows usb_subr.c, usbdi.h and if_cdce.c. The net80211 lifecycle and software encryption path follow if_run.c. The independent kernel build uses release 11.1. [Source set checksums](https://cdn.netbsd.org/pub/NetBSD/NetBSD-11.1/source/sets/SHA512) are recorded under tools.
* [Linux v6.12 mt76](https://github.com/torvalds/linux/tree/adc218676eef25575469234709c2d87185ca223a/drivers/net/wireless/mediatek/mt76/) supplied the command descriptors, USB vendor recipient values, endpoint ordering, chip reset, DMA sequencing, MCU formats, data descriptor fields and hardware constants. See mt7921/usb.c, mt792x_usb.c, mt792x_regs.h, usb.c, mt76_connac_mcu.[ch], mt76_connac2_mac.h, mt76_connac_mac.c and mt7921/{mac,mcu,main,init}.c.
* [OpenBSD mwx](https://github.com/openbsd/src/tree/c6238d555598004b4dd9a7b5bae513f71b0019ae/sys/dev/pci) provided a BSD comparison for BSS, station and wireless-table records. Its PCI DMA implementation does not apply to this USB device.
* [MediaTek device firmware](firmware/README.md) has its own terms and provenance. Only the documented pair is supported. The installer checks the complete files. The driver also checks the image sizes, region addresses, lengths, format, dates and build record before device writes.

## Notices

The project license covers original work. Corresponding notices for the BSD driver patterns and ISC-licensed mt76 implementation references follow.

if_run.c

```
Copyright (c) 2008-2010 Damien Bergamini <damien.bergamini@free.fr>

Permission to use, copy, modify, and distribute this software for any
purpose with or without fee is hereby granted, provided that the above
copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
```

if_mwx.c

```
Copyright (c) 2022 Claudio Jeker <claudio@openbsd.org>
Copyright (c) 2021 MediaTek Inc.
Copyright (c) 2021 Lorenzo Bianconi <lorenzo.bianconi83@gmail.com>
Copyright (c) 2017 Stefan Sperling <stsp@openbsd.org>
Copyright (c) 2016 Felix Fietkau <nbd@nbd.name>
Copyright (c) 2007-2010 Damien Bergamini <damien.bergamini@free.fr>

Permission to use, copy, modify, and/or distribute this software for any
purpose with or without fee is hereby granted, provided that the above
copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
```

if_mwxreg.h

```
Copyright (c) 2022 Claudio Jeker <claudio@openbsd.org>
Copyright (C) 2021 MediaTek Inc.
Copyright (C) 2016 Felix Fietkau <nbd@nbd.name>

Permission to use, copy, modify, and/or distribute this software for any
purpose with or without fee is hereby granted, provided that the above
copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
```

mt76 (ISC)

```
Copyright (C) 2016 Felix Fietkau <nbd@nbd.name>
Copyright (C) 2018 Lorenzo Bianconi <lorenzo.bianconi83@gmail.com>
Copyright (C) 2020, 2022, 2023 MediaTek Inc.

Permission to use, copy, modify, and/or distribute this software for any
purpose with or without fee is hereby granted, provided that the above
copyright notice and this permission notice appear in all copies.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES
WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR
ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES
WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN
ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF
OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
```
