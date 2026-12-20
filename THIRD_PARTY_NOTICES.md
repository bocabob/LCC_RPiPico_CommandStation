# Third-party notices

The station's firmware is built from three kinds of code:

- **This project's own files**, under the BSD 2-Clause License in [LICENSE](LICENSE).
- **Third-party code kept in this repository** (vendored), each part under its own license.
- **Third-party code linked in at build time** from the Arduino-Pico core and three Arduino
  libraries, which are not in this repository.

Every firmware image (`.uf2` or `.bin`) holds all three. Their licenses ask for these notices to go
with it, so this file and the [licenses/](licenses/) folder belong with every firmware release, and
their text in the documentation of any board sold with the firmware on it.

As built on 2026-12-08, when the core moved to 6.5.0: Arduino-Pico 6.5.0, ACAN2517 1.1.16,
I2C_EEPROM 1.9.4, RPiPico-RA8876 1.0.0. That build's map (int_v1, Pico 2 W) loads lwIP's
`lwiperf.c` (Simon Goldschmidt's copyright) for the core's wrappers, but keeps none of its code.
Check this file again when one of them changes or a library is added. The build's linker map
(`build/rp2040.rp2040.rpipico2w/LCC_RPiPico_CommandStation.ino.map`) lists everything linked in.

## Summary

| Component | Where | License | Build |
|---|---|---|---|
| OpenLcbCLib | `src/openlcb/`, `src/drivers/canbus/`, `src/utilities/`; adapted from its templates and BasicNode example: `openlcb_user_config.*`, `can_user_config.h`, `src/pico/rpi_pico_*`, `callbacks_can.*`, `callbacks_olcb.*`, `callbacks_config_mem.*` | BSD-2-Clause | both |
| OpenDccCLib | `src/dcc/`; adapted from its template: `dcc_user_config.h` | BSD-2-Clause | both |
| BBCapTouch | `src/application_drivers/my_bb_captouch.*` | Apache-2.0 | both |
| Arduino-Pico core, with ArduinoCore-API and the core's SPI, Wire, LittleFS, PicoOTA and Updater libraries, and its OTA boot loader | linked | LGPL-2.1 | both |
| The core's WiFi, lwIP_CYW43 and lwIP_Ethernet libraries | linked | LGPL-2.1 | Pico 2 W |
| LEAmDNS (the core's mDNS library) | linked | MIT | Pico 2 W |
| DHCP server (in the core's WiFi library) | linked | MIT | Pico 2 W |
| Raspberry Pi Pico SDK | linked | BSD-3-Clause | both |
| TinyUSB (in the Pico SDK) | linked | MIT | both |
| littlefs (in the core's LittleFS library and OTA boot loader) | linked | BSD-3-Clause | both |
| uzlib (in the OTA boot loader) | linked | zlib | both |
| lwIP (in the Pico SDK) | linked | BSD-3-Clause | Pico 2 W |
| cyw43-driver, with the CYW43439 WiFi firmware (in the Pico SDK) | linked | Raspberry Pi's license for it | Pico 2 W |
| RPiPico-RA8876 (the display library) | Arduino library | FreeBSD, BSD and MIT notices | both |
| ACAN2517 (the CAN controller) | Arduino library | MIT | both |
| I2C_EEPROM | Arduino library | MIT | both |
| newlib, libgcc, libstdc++ | the compiler toolchain | see the last section | both |

## What a firmware release has to carry

1. **These notices:** this file and [licenses/](licenses/), next to the image, or their text in the
   product's manual.
2. **The LGPL's source offer.** The Arduino-Pico core is linked into the image, so whoever receives
   the image must be able to build it again with a changed core (LGPL-2.1, section 6). This
   repository's complete source covers the application. The core's source, for the exact version
   used (arduino-pico 6.5.0, <https://github.com/earlephilhower/arduino-pico>), has to be offered
   from the same place as the image. On GitHub, attach the core's source archive to the release,
   or at the least link its exact tag.
3. **Raspberry Pi chips only, for the WiFi driver.** The cyw43-driver may be used only with a
   semiconductor device made by Raspberry Pi; here it runs on the RP2350. Its author's own license
   for it forbids commercial use. Raspberry Pi's license (below) is the one that allows a product
   built on a Raspberry Pi chip.

## OpenLcbCLib and OpenDccCLib

- OpenLcbCLib, <https://github.com/JimKueneman/OpenLcbCLib>:
  Copyright (c) 2024, 2025, 2026, Jim Kueneman. `openlcb_application_dcc_cv.c` and `.h`:
  Copyright (c) 2026, Bob Gamble (written for this project and contributed to the library).
- OpenDccCLib, <https://github.com/JimKueneman/OpenDccCLib>: Copyright (c) 2026, Jim Kueneman.

Both are distributed under this license:

```
All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

 - Redistributions of source code must retain the above copyright notice,
   this list of conditions and the following disclaimer.

 - Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.
```

## BBCapTouch

BitBank Capacitive Touch Sensor Library, written by Larry Bank,
<https://github.com/bitbank2/bb_captouch>. Copyright 2023 BitBank Software, Inc. Modified by
Bob Gamble to start it on the RP2350's second I2C port (`my_bb_captouch.*`, whose headers say so).

```
Licensed under the Apache License, Version 2.0 (the "License");
you may not use this file except in compliance with the License.
You may obtain a copy of the License at
   http://www.apache.org/licenses/LICENSE-2.0
Unless required by applicable law or agreed to in writing, software
distributed under the License is distributed on an "AS IS" BASIS,
WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
See the License for the specific language governing permissions and
limitations under the License.
```

The full text is [licenses/Apache-2.0.txt](licenses/Apache-2.0.txt).

## Arduino-Pico core

Arduino-Pico, <https://github.com/earlephilhower/arduino-pico>, version 6.5.0: Copyright (c) Earle
F. Philhower, III and contributors, with parts from the ESP8266 Arduino core and from Arduino's
ArduinoCore-API. The parts linked into this firmware (the core itself, ArduinoCore-API, the SPI,
Wire, LittleFS, PicoOTA, Updater, WiFi, lwIP_CYW43 and lwIP_Ethernet libraries, and the OTA boot
loader that applies a firmware update at boot) are under the GNU Lesser General Public License,
version 2.1 or later. The full text is [licenses/LGPL-2.1.txt](licenses/LGPL-2.1.txt).

## Raspberry Pi Pico SDK

<https://github.com/raspberrypi/pico-sdk>

```
Copyright 2020 (c) 2020 Raspberry Pi (Trading) Ltd.

Redistribution and use in source and binary forms, with or without modification, are permitted provided that the
following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this list of conditions and the following
   disclaimer.

2. Redistributions in binary form must reproduce the above copyright notice, this list of conditions and the following
   disclaimer in the documentation and/or other materials provided with the distribution.

3. Neither the name of the copyright holder nor the names of its contributors may be used to endorse or promote products
   derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY EXPRESS OR IMPLIED WARRANTIES,
INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY,
WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF
THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

## cyw43-driver and the CYW43439 WiFi firmware

<https://github.com/georgerobotics/cyw43-driver>, as included in the Pico SDK, with the WiFi chip's
firmware it carries. Used under Raspberry Pi's license for it:

```
Copyright (C) 2019-2022 George Robotics Pty Ltd

Raspberry Pi Ltd (Licensor) hereby grants to you a non-exclusive license to
use this software solely with the Licensor's microcontroller chip (RP2040) or
any other semiconductor device produced by the Licensor. No other use is
permitted under the terms of this licence.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. The software can only be used and redistributed in conjunction with RP2040
   or any other semiconductor device produced by the Licensor.
2. Redistributions of source code must retain the above copyright notice,
   this list of conditions and the following disclaimer.
3. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE LICENSOR AND COPYRIGHT OWNER "AS IS" AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE LICENSOR OR COPYRIGHT OWNER BE LIABLE FOR
ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR
SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER
CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY,
OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

This software is also available from the copyright owner under different
terms (see ./LICENSE)
```

## lwIP

<https://savannah.nongnu.org/projects/lwip/>, as included in the Pico SDK.

```
Copyright (c) 2001, 2002 Swedish Institute of Computer Science.
All rights reserved.

Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice,
   this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.
3. The name of the author may not be used to endorse or promote products
   derived from this software without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE AUTHOR ``AS IS'' AND ANY EXPRESS OR IMPLIED
WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT
SHALL THE AUTHOR BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL,
EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT
OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING
IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY
OF SUCH DAMAGE.
```

## littlefs

<https://github.com/littlefs-project/littlefs>, as included in the core's LittleFS library.

```
Copyright (c) 2022, The littlefs authors.
Copyright (c) 2017, Arm Limited. All rights reserved.

Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

-  Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.
-  Redistributions in binary form must reproduce the above copyright notice, this
   list of conditions and the following disclaimer in the documentation and/or
   other materials provided with the distribution.
-  Neither the name of ARM nor the names of its contributors may be used to
   endorse or promote products derived from this software without specific prior
   written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR
ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND ON
ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.
```

## uzlib

<https://github.com/pfalcon/uzlib>, its decompressor, as included in the core's OTA boot loader.

```
uzlib - Deflate/Zlib-compatible LZ77 compression/decompression library

Copyright (c) 2003 Joergen Ibsen
Copyright (c) 1997-2014 Simon Tatham
Copyright (c) 2014-2020 Paul Sokolovsky

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

1. The origin of this software must not be misrepresented; you must
   not claim that you wrote the original software. If you use this
   software in a product, an acknowledgment in the product
   documentation would be appreciated but is not required.

2. Altered source versions must be plainly marked as such, and must
   not be misrepresented as being the original software.

3. This notice may not be removed or altered from any source
   distribution.
```

## MIT-licensed components

- **TinyUSB**, <https://github.com/hathach/tinyusb>, as included in the Pico SDK:
  Copyright (c) 2018, hathach (tinyusb.org).
- **LEAmDNS**, the core's mDNS library (from the ESP8266 Arduino core): (c) 2018, LaborEtArs.
- **DHCP server** in the core's WiFi library (from MicroPython):
  Copyright (c) 2018-2019 Damien P. George.
- **ACAN2517**, <https://github.com/pierremolinaro/acan2517>: Copyright (c) 2018 Pierre Molinaro.
- **I2C_EEPROM**, <https://github.com/RobTillaart/I2C_EEPROM>: Copyright (c) 2011-2025 Rob Tillaart.

Each is distributed under this license:

```
Permission is hereby granted, free of charge, to any person obtaining a copy
of this software and associated documentation files (the "Software"), to deal
in the Software without restriction, including without limitation the rights
to use, copy, modify, merge, publish, distribute, sublicense, and/or sell
copies of the Software, and to permit persons to whom the Software is
furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all
copies or substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR
IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE
AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER
LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,
OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE
SOFTWARE.
```

## RPiPico-RA8876

<https://github.com/bocabob/RPiPico-RA8876>, the display library. It is derived from Bodmer's
TFT_eSPI_RA8876, which grew from Adafruit's ILI9341 and GFX libraries, and its RA8876 register
sequences follow the RA8876_t3 / RA8876_RP2040 library. Its `license.txt` carries these notices.

Bodmer's original code:

```
Software License Agreement (FreeBSD License)

Copyright (c) 2023 Bodmer (https://github.com/Bodmer)

All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

1. Redistributions of source code must retain the above copyright notice, this
   list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright notice,
   this list of conditions and the following disclaimer in the documentation
   and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED
WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE
DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR
ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES
(INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES;
LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION) HOWEVER CAUSED AND
ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT LIABILITY, OR TORT
(INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE OF THIS
SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

The views and conclusions contained in the software and documentation are those
of the authors and should not be interpreted as representing official policies,
either expressed or implied, of the FreeBSD Project.
```

The Adafruit_GFX functions:

```
Software License Agreement (BSD License)

Copyright (c) 2012 Adafruit Industries.  All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions are met:

- Redistributions of source code must retain the above copyright notice,
  this list of conditions and the following disclaimer.
- Redistributions in binary form must reproduce the above copyright notice,
  this list of conditions and the following disclaimer in the documentation
  and/or other materials provided with the distribution.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
POSSIBILITY OF SUCH DAMAGE.
```

The Adafruit_ILI9341 library it started from (MIT):

```
  This is our library for the Adafruit  ILI9341 Breakout and Shield
  ----> http://www.adafruit.com/products/1651

  Check out the links above for our tutorials and wiring diagrams
  These displays use SPI to communicate, 4 or 5 pins are required to
  interface (RST is optional)
  Adafruit invests time and resources providing this open source code,
  please support Adafruit and open-source hardware by purchasing
  products from Adafruit!

  Written by Limor Fried/Ladyada for Adafruit Industries.
  MIT license, all text above must be included in any redistribution
```

The RA8876 register sequences:

```
Copyright (c) 2017-2024 Warren Watson. Modified by mjs513, KurtE and MorganS.

Permission is hereby granted, free of charge, to any person obtaining a copy of this
software and associated documentation files (the "Software"), to deal in the Software
without restriction, including without limitation the rights to use, copy, modify, merge,
publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons
to whom the Software is furnished to do so, subject to the following conditions:

The above copyright notice and this permission notice shall be included in all copies or
substantial portions of the Software.

THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED,
INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR
PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE
FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR
OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER
DEALINGS IN THE SOFTWARE.
```

## The C library and compiler runtime

The compiler toolchain (pqt-gcc, from Arduino-Pico) links in:

- **newlib**, the C library: Copyright Red Hat, Inc. and others, under the BSD-style and similar
  permissive licenses collected in newlib's `COPYING.NEWLIB`
  (<https://sourceware.org/git/?p=newlib-cygwin.git;a=blob;f=COPYING.NEWLIB>).
- **libgcc and libstdc++**: GPL-3.0 with the GCC Runtime Library Exception, which puts no
  conditions on a program compiled with GCC.
