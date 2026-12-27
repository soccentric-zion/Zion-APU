# Zion-APU

## Overview

Zion-APU is the Linux side of the Zion APU to RPU link: the `zion-apud` daemon and `zion-apuctl` CLI, written in C/C++. It runs on the Cortex-A53 cores of a Zynq UltraScale+ (Kria KV260 / K26) and can also run on a PC against a simulator.

## How it fits

![How Zion-APU fits in](docs/diagrams/system.drawio.svg)

`zion-apud` talks to the Cortex-R5F firmware of Zion-RPU over RPMsg with FlatBuffers messages. meta-zion builds it into the image, and Zion-Deploy can copy it to a board over SSH.

## Getting started

See [Getting started](docs/getting-started.md).

Background and reference: [docs/overview.md](docs/overview.md).

## License

Dual licensed: AGPL-3.0-only (see [LICENSE](LICENSE)), or a production license for closed-source products (contact info@soccentric.com). Third-party code keeps its own license.
