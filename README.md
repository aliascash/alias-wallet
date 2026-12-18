# ALIAS
[![Latest develop build](https://img.shields.io/github/v/release/aliascash/alias-wallet?include_prereleases&label=Develop-Build)](https://github.com/aliascash/alias-wallet/releases)
[![Build Status Master](https://github.com/aliascash/alias-wallet/actions/workflows/build-master.yml/badge.svg)](https://github.com/aliascash/alias-wallet/actions)
[![Build Status Develop](https://github.com/aliascash/alias-wallet/actions/workflows/build-develop.yml/badge.svg)](https://github.com/aliascash/alias-wallet/actions)

ALIAS is a Secure Proof-of-Stake (PoSv3) Network with Anonymous Transaction Capability.

ALIAS utilizes a range of proven cryptographic techniques to achieve un-linkable,
un-traceable and anonymous transactions on its underlaying blockchain and also protects
the users identity by running all the network nodes as Tor hidden services.

# Licensing

- SPDX-FileCopyrightText: © 2025 ALIAS Developers
- SPDX-FileCopyrightText: © 2020 Alias Developers
- SPDX-FileCopyrightText: © 2016 SpectreCoin Developers
- SPDX-FileCopyrightText: © 2014 ShadowCoin Developers
- SPDX-FileCopyrightText: © 2014 BlackCoin Developers
- SPDX-FileCopyrightText: © 2013 NovaCoin Developers
- SPDX-FileCopyrightText: © 2011 PPCoin Developers
- SPDX-FileCopyrightText: © 2009 Bitcoin Developers

SPDX-License-Identifier: MIT

# Social
- [BitcoinTalk](https://bitcointalk.org/index.php?topic=4434053.0)
- [Discord](https://discord.com/invite/m4FuKQN2VH)
- [Facebook](https://www.facebook.com/StakingALIAS)
- [Telegram](https://t.me/StakingALIAS)
- [X](https://x.com/StakingALIAS)

## Key Privacy Technology

Anonymous token creation: Through the use of dual key stealth technology, ALIAS provides
the ability to generate ‘private coins’ by consuming 'public coins'. Private coins can then be
sent through an implementation of ring signatures based on the Cryptonote protocol
to eliminate any transaction history. The wallet offers the opportunity to transfer your
balance between public coins and private coins.

Built in Tor: The ALIAS software offers a full integration of [Tor](https://www.torproject.org/)
so that the ALIAS client runs exclusively as a Tor hidden service using a .onion
address to connect to other clients in the network. Your real IP address is
therefore protected at all times.

## Basic Coin Specs V3/V4
<table>
<tr><td>Algo</td><td>PoSv3/PoAS</td></tr>
<tr><td>Block Time</td><td>96 Seconds</td></tr>
<tr><td>Difficulty Retargeting</td><td>Every Block (Moving average of last 24 hours)</td></tr>
<tr><td>Initial Coin Supply</td><td>20,000,000 ALIAS</td></tr>
<tr><td>Funding Coin Supply</td><td>3,000,000 ALIAS</td></tr>
<tr><td>Coin Supply (PoS Phase)</td><td>3 private or 2 public coins reward per block, depending on what you're staking</td></tr>
<tr><td>Stake Maturity</td><td>450 blocks (~12 hours)</td></tr>
<tr><td>Confirmations</td><td>6 blocks<br>10 blocks (private transaction)</td></tr>
<tr><td>Base Fee</td><td>0.0001 ALIAS</td></tr>
<tr><td>Ring Size</td><td>fix 10</td></tr>
</table>

## Further documentation

For detailed description and further documentation have a look at our [Wiki](https://github.com/aliascash/documentation/wiki).

 Like to build from source? Go straight to these pages there:
* Build on and for [Windows](https://github.com/aliascash/documentation/wiki/Build-Windows)
* Build on and for [Mac](https://github.com/aliascash/documentation/wiki/Build-Mac)
* Separate pages for different flavours of Linux are also available there

CI/CD: the GitHub Actions secrets and variables required by the build workflows are
documented in [doc/CI-SECRETS.md](doc/CI-SECRETS.md).

#### UI development

The ALIAS 5.1 wallet UI is the Electron app in
[alias-wallet-ui](https://github.com/aliascash/alias-wallet-ui). It runs this daemon
(`aliaswalletd`) in the background and talks to it over JSON-RPC.

The files under `src/qt/res/` belong to the legacy Qt wallet (4.4.x). They came from the
`develop` branch of alias-wallet-ui. Do not modify them here.
