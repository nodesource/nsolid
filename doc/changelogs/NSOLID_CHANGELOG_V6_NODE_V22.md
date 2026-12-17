# N|Solid Changelog

<!--lint disable maximum-line-length no-literal-urls prohibited-strings-->

## 2026-12-17, Version 22.24.0-nsolid-v6.3.12 'Jod'

### Commits

* \[[`9030ea6a12`](https://github.com/nodesource/nsolid/commit/9030ea6a12)] - **agents**: handle grpc without a connection (Santiago Gimeno) [#763](https://github.com/nodesource/nsolid/pull/763)
* \[[`090d218073`](https://github.com/nodesource/nsolid/commit/090d218073)] - **agents**: keep OTLP configuration alive on disable (Santiago Gimeno) [#746](https://github.com/nodesource/nsolid/pull/746)
* \[[`8c2abf34e0`](https://github.com/nodesource/nsolid/commit/8c2abf34e0)] - **deps**: update protobuf to v37.0 (Santiago Gimeno) [#757](https://github.com/nodesource/nsolid/pull/757)
* \[[`7b6997f1f3`](https://github.com/nodesource/nsolid/commit/7b6997f1f3)] - **deps**: update libcurl to 8.24.0 (Santiago Gimeno) [#756](https://github.com/nodesource/nsolid/pull/756)
* \[[`f82ead0e55`](https://github.com/nodesource/nsolid/commit/f82ead0e55)] - **lib**: preserve HTTP2 END\_STREAM with tracing (Santiago Gimeno) [#761](https://github.com/nodesource/nsolid/pull/761)
* \[[`241bb72d6b`](https://github.com/nodesource/nsolid/commit/241bb72d6b)] - **test**: read resumed zmq metrics from the agent bus (Bryce Baril) [#755](https://github.com/nodesource/nsolid/pull/755)

## 2026-12-09, Version 22.24.0-nsolid-v6.3.11 'Jod'

### Commits

* \[[`441d432328`](https://github.com/nodesource/nsolid/commit/441d432328)] - Merge tag 'v22.24.0' into node-v22.24.0-nsolid-v6.3.11-release (Santiago Gimeno) [#754](https://github.com/nodesource/nsolid/pull/754)
* \[[`027c8714c2`](https://github.com/nodesource/nsolid/commit/027c8714c2)] - **agents**: reserve pending ZMQ profiles before start (Santiago Gimeno) [#709](https://github.com/nodesource/nsolid/pull/709)
* \[[`e71aeaeefb`](https://github.com/nodesource/nsolid/commit/e71aeaeefb)] - **agents**: avoid grpc profile start signal deadlocks (Santiago Gimeno) [#744](https://github.com/nodesource/nsolid/pull/744)
* \[[`f6717a5420`](https://github.com/nodesource/nsolid/commit/f6717a5420)] - **agents**: fix StatsD transport and metric handling (Santiago Gimeno) [#717](https://github.com/nodesource/nsolid/pull/717)
* \[[`a6b598d867`](https://github.com/nodesource/nsolid/commit/a6b598d867)] - **agents**: stop OTLP before static destruction (Santiago Gimeno) [#730](https://github.com/nodesource/nsolid/pull/730)
* \[[`569f4a78e6`](https://github.com/nodesource/nsolid/commit/569f4a78e6)] - **agents**: fix zmq profile shutdown races (Santiago Gimeno) [#729](https://github.com/nodesource/nsolid/pull/729)
* \[[`02bd1df235`](https://github.com/nodesource/nsolid/commit/02bd1df235)] - **agents**: fetch the OTLP resource once per batch (Santiago Gimeno) [#727](https://github.com/nodesource/nsolid/pull/727)
* \[[`6cdb113312`](https://github.com/nodesource/nsolid/commit/6cdb113312)] - **agents**: harden ZMQ command handling (Santiago Gimeno) [#716](https://github.com/nodesource/nsolid/pull/716)
* \[[`f448b41a85`](https://github.com/nodesource/nsolid/commit/f448b41a85)] - **agents**: fix grpc queue shutdown races (Santiago Gimeno) [#712](https://github.com/nodesource/nsolid/pull/712)
* \[[`ccf5e47a21`](https://github.com/nodesource/nsolid/commit/ccf5e47a21)] - **agents**: forget deleted continuous profile streams (Bryce Baril) [nodesource/nsolid-private#133](https://github.com/nodesource/nsolid-private/pull/133)
* \[[`8880837cc7`](https://github.com/nodesource/nsolid/commit/8880837cc7)] - **agents**: avoid writes after command stream shutdown (Bryce Baril) [nodesource/nsolid-private#122](https://github.com/nodesource/nsolid-private/pull/122)
* \[[`f3c801b23e`](https://github.com/nodesource/nsolid/commit/f3c801b23e)] - **agents**: handle vendor metrics export failures (Santiago Gimeno) [#667](https://github.com/nodesource/nsolid/pull/667)
* \[[`8dd9d6de9a`](https://github.com/nodesource/nsolid/commit/8dd9d6de9a)] - **agents**: export latency histograms through OTLP (Santiago Gimeno) [#610](https://github.com/nodesource/nsolid/pull/610)
* \[[`29202b7093`](https://github.com/nodesource/nsolid/commit/29202b7093)] - **agents**: fix exit after snapshots while profiling (Bryce Baril) [#573](https://github.com/nodesource/nsolid/pull/573)
* \[[`f5524f2f45`](https://github.com/nodesource/nsolid/commit/f5524f2f45)] - **agents**: parse gRPC insecure flag safely (Santiago Gimeno) [#664](https://github.com/nodesource/nsolid/pull/664)
* \[[`22f28d8931`](https://github.com/nodesource/nsolid/commit/22f28d8931)] - **agents**: use current config for asset requests (Santiago Gimeno) [#659](https://github.com/nodesource/nsolid/pull/659)
* \[[`4c15efcb94`](https://github.com/nodesource/nsolid/commit/4c15efcb94)] - **agents**: identify vendor metric sources (Santiago Gimeno) [#657](https://github.com/nodesource/nsolid/pull/657)
* \[[`0fc65e67f2`](https://github.com/nodesource/nsolid/commit/0fc65e67f2)] - **agents**: format gRPC client certificate changes (Santiago Gimeno) [#574](https://github.com/nodesource/nsolid/pull/574)
* \[[`ee4835a963`](https://github.com/nodesource/nsolid/commit/ee4835a963)] - **agents**: identify Dynatrace thread gauges (Santiago Gimeno) [#656](https://github.com/nodesource/nsolid/pull/656)
* \[[`b51d017f28`](https://github.com/nodesource/nsolid/commit/b51d017f28)] - **agents**: seed vendor metric counter baselines (Santiago Gimeno) [#655](https://github.com/nodesource/nsolid/pull/655)
* \[[`3cf4364f47`](https://github.com/nodesource/nsolid/commit/3cf4364f47)] - **agents**: preserve negotiated ZMQ version (Santiago Gimeno) [#654](https://github.com/nodesource/nsolid/pull/654)
* \[[`fa53d1a701`](https://github.com/nodesource/nsolid/commit/fa53d1a701)] - **agents**: refresh StatsD format on config changes (Santiago Gimeno) [#653](https://github.com/nodesource/nsolid/pull/653)
* \[[`6652339442`](https://github.com/nodesource/nsolid/commit/6652339442)] - **agents**: reject malformed ZMQ commands (Santiago Gimeno) [#652](https://github.com/nodesource/nsolid/pull/652)
* \[[`84548c5aac`](https://github.com/nodesource/nsolid/commit/84548c5aac)] - **agents**: delete cached metrics for dead threads (Santiago Gimeno) [#431](https://github.com/nodesource/nsolid/pull/431)
* \[[`794a34fd34`](https://github.com/nodesource/nsolid/commit/794a34fd34)] - **agents**: fix ZMQ exit profile identifiers (Santiago Gimeno) [#597](https://github.com/nodesource/nsolid/pull/597)
* \[[`f4f9839681`](https://github.com/nodesource/nsolid/commit/f4f9839681)] - **agents**: back off command stream reconnects (Santiago Gimeno) [#601](https://github.com/nodesource/nsolid/pull/601)
* \[[`6a17cbf491`](https://github.com/nodesource/nsolid/commit/6a17cbf491)] - **agents**: export span events and links (Santiago Gimeno) [#609](https://github.com/nodesource/nsolid/pull/609)
* \[[`5eca4b0209`](https://github.com/nodesource/nsolid/commit/5eca4b0209)] - **agents**: honor gRPC heap redaction requests (Santiago Gimeno) [#629](https://github.com/nodesource/nsolid/pull/629)
* \[[`672db1f0a2`](https://github.com/nodesource/nsolid/commit/672db1f0a2)] - **agents,deps,test**: fix client certificate recovery (Santiago Gimeno) [#574](https://github.com/nodesource/nsolid/pull/574)
* \[[`422041cf39`](https://github.com/nodesource/nsolid/commit/422041cf39)] - **agents,src**: format the exit reporting changes (Bryce Baril) [#573](https://github.com/nodesource/nsolid/pull/573)
* \[[`025f20ae53`](https://github.com/nodesource/nsolid/commit/025f20ae53)] - **agents,src**: report fatal exits and bound shutdown (Bryce Baril) [#573](https://github.com/nodesource/nsolid/pull/573)
* \[[`6bc0650b22`](https://github.com/nodesource/nsolid/commit/6bc0650b22)] - **agents,test**: fix grpc auth failure test timeout (Bryce Baril) [#692](https://github.com/nodesource/nsolid/pull/692)
* \[[`1a632f0864`](https://github.com/nodesource/nsolid/commit/1a632f0864)] - **agents,test**: support gRPC client certificates (Bryce Baril) [#574](https://github.com/nodesource/nsolid/pull/574)
* \[[`964ac6dd60`](https://github.com/nodesource/nsolid/commit/964ac6dd60)] - **benchmark**: add HTTP client tracing benchmark (Santiago Gimeno) [#719](https://github.com/nodesource/nsolid/pull/719)
* \[[`85cb8c74b2`](https://github.com/nodesource/nsolid/commit/85cb8c74b2)] - **benchmark**: add N|Solid tracing benchmarks (Santiago Gimeno) [#718](https://github.com/nodesource/nsolid/pull/718)
* \[[`239df88ddc`](https://github.com/nodesource/nsolid/commit/239df88ddc)] - **build**: ship the N|Solid changelog in binary archives (Bryce Baril) [#722](https://github.com/nodesource/nsolid/pull/722)
* \[[`cc7892f951`](https://github.com/nodesource/nsolid/commit/cc7892f951)] - **build**: pin base85 for the agent tests (Bryce Baril) [#721](https://github.com/nodesource/nsolid/pull/721)
* \[[`7e6a9d7855`](https://github.com/nodesource/nsolid/commit/7e6a9d7855)] - **build**: stop the install when ncm-ng's dependencies fail to install (Bryce Baril) [#695](https://github.com/nodesource/nsolid/pull/695)
* \[[`08b37f0823`](https://github.com/nodesource/nsolid/commit/08b37f0823)] - **build**: honor shared agent dependencies (Santiago Gimeno) [#754](https://github.com/nodesource/nsolid/pull/754)
* \[[`0c790f57ce`](https://github.com/nodesource/nsolid/commit/0c790f57ce)] - **(CVE-2026-137197, CVE-2026-137198, CVE-2026-137199)** **deps**: update npm's cross-spawn to 7.1.1 (Santiago Gimeno) [#754](https://github.com/nodesource/nsolid/pull/754)
* \[[`4f2e849476`](https://github.com/nodesource/nsolid/commit/4f2e849476)] - **(CVE-2026-140242)** **deps**: update npm's tar to 7.5.24 (Santiago Gimeno) [#754](https://github.com/nodesource/nsolid/pull/754)
* \[[`ee7b181f71`](https://github.com/nodesource/nsolid/commit/ee7b181f71)] - **deps**: upgrade ncm-ng to 2.9.10 (Santiago Gimeno) [#754](https://github.com/nodesource/nsolid/pull/754)
* \[[`4ee89c5882`](https://github.com/nodesource/nsolid/commit/4ee89c5882)] - **deps**: fix V8 redaction patches (Bryce Baril) [nodesource/nsolid-private#127](https://github.com/nodesource/nsolid-private/pull/127)
* \[[`b08f228de6`](https://github.com/nodesource/nsolid/commit/b08f228de6)] - **deps**: update libcurl to 8.23.0 (Santiago Gimeno) [#708](https://github.com/nodesource/nsolid/pull/708)
* \[[`ef19c9ce19`](https://github.com/nodesource/nsolid/commit/ef19c9ce19)] - **deps**: add support for exporting Summary via OTLP (Santiago Gimeno) [#710](https://github.com/nodesource/nsolid/pull/710)
* \[[`4021ccb58a`](https://github.com/nodesource/nsolid/commit/4021ccb58a)] - **deps**: update to opentelemetry 1.30.0 (Santiago Gimeno) [#710](https://github.com/nodesource/nsolid/pull/710)
* \[[`82a427934b`](https://github.com/nodesource/nsolid/commit/82a427934b)] - **deps**: fix CPU profile timestamp truncation (Santiago Gimeno) [#600](https://github.com/nodesource/nsolid/pull/600)
* \[[`00273ccd70`](https://github.com/nodesource/nsolid/commit/00273ccd70)] - **doc,lib**: clarify heap snapshot policy scope (Bryce Baril) [nodesource/nsolid-private#127](https://github.com/nodesource/nsolid-private/pull/127)
* \[[`ac48f0698f`](https://github.com/nodesource/nsolid/commit/ac48f0698f)] - **doc,lib**: list the gRPC client certificate variables in --help (Bryce Baril) [#574](https://github.com/nodesource/nsolid/pull/574)
* \[[`384f91927b`](https://github.com/nodesource/nsolid/commit/384f91927b)] - **http**: end aborted pipelined server spans (Santiago Gimeno) [#731](https://github.com/nodesource/nsolid/pull/731)
* \[[`1617c68426`](https://github.com/nodesource/nsolid/commit/1617c68426)] - **http**: bind client response otel context (Santiago Gimeno) [#719](https://github.com/nodesource/nsolid/pull/719)
* \[[`241c094223`](https://github.com/nodesource/nsolid/commit/241c094223)] - **http**: bind ClientRequest otel context via emit (Santiago Gimeno) [#719](https://github.com/nodesource/nsolid/pull/719)
* \[[`aa601c62a4`](https://github.com/nodesource/nsolid/commit/aa601c62a4)] - **lib**: fix http2 raw headers with tracing (Santiago Gimeno) [#747](https://github.com/nodesource/nsolid/pull/747)
* \[[`2688757201`](https://github.com/nodesource/nsolid/commit/2688757201)] - **lib**: complete stored DNS and HTTP spans (Santiago Gimeno) [#743](https://github.com/nodesource/nsolid/pull/743)
* \[[`8c32b47f62`](https://github.com/nodesource/nsolid/commit/8c32b47f62)] - **lib**: use JSONStringify() for lookupService (Santiago Gimeno) [#727](https://github.com/nodesource/nsolid/pull/727)
* \[[`62008f50db`](https://github.com/nodesource/nsolid/commit/62008f50db)] - **lib**: initialize OTel context storage lazily (Santiago Gimeno) [#754](https://github.com/nodesource/nsolid/pull/754)
* \[[`da0913aa4b`](https://github.com/nodesource/nsolid/commit/da0913aa4b)] - **lib**: avoid function binding in context.with (Santiago Gimeno) [#719](https://github.com/nodesource/nsolid/pull/719)
* \[[`8010ad6144`](https://github.com/nodesource/nsolid/commit/8010ad6144)] - **lib**: fix listener wrapping of bound emitters (Santiago Gimeno) [#719](https://github.com/nodesource/nsolid/pull/719)
* \[[`3393e0e6b7`](https://github.com/nodesource/nsolid/commit/3393e0e6b7)] - **lib**: use off-heap buffers for tracing IDs (Santiago Gimeno) [#718](https://github.com/nodesource/nsolid/pull/718)
* \[[`ecb543cf7d`](https://github.com/nodesource/nsolid/commit/ecb543cf7d)] - **lib**: keep internal span options private (Santiago Gimeno) [#707](https://github.com/nodesource/nsolid/pull/707)
* \[[`dc6fa7df47`](https://github.com/nodesource/nsolid/commit/dc6fa7df47)] - **lib**: enforce configured tag limits (Santiago Gimeno) [#666](https://github.com/nodesource/nsolid/pull/666)
* \[[`968aa7882b`](https://github.com/nodesource/nsolid/commit/968aa7882b)] - **lib**: fix OpenTelemetry epoch time detection (Santiago Gimeno) [#663](https://github.com/nodesource/nsolid/pull/663)
* \[[`624244aa79`](https://github.com/nodesource/nsolid/commit/624244aa79)] - **lib**: capture http.route for HTTP metrics (Santiago Gimeno) [#431](https://github.com/nodesource/nsolid/pull/431)
* \[[`79dd918a92`](https://github.com/nodesource/nsolid/commit/79dd918a92)] - **lib**: fix OpenTelemetry span time inputs (Santiago Gimeno) [#631](https://github.com/nodesource/nsolid/pull/631)
* \[[`f9fe288202`](https://github.com/nodesource/nsolid/commit/f9fe288202)] - **lib,src**: keep tracing IDs as words until needed (Santiago Gimeno) [#723](https://github.com/nodesource/nsolid/pull/723)
* \[[`130a329b81`](https://github.com/nodesource/nsolid/commit/130a329b81)] - **lib,src**: fix boolean configuration handling (Santiago Gimeno) [#715](https://github.com/nodesource/nsolid/pull/715)
* \[[`edf0adc553`](https://github.com/nodesource/nsolid/commit/edf0adc553)] - **lib,src**: fix metrics interval reconfiguration (Santiago Gimeno) [#472](https://github.com/nodesource/nsolid/pull/472)
* \[[`ec7eb24665`](https://github.com/nodesource/nsolid/commit/ec7eb24665)] - **lib,src,agents**: end upgrade spans and bound queues (Santiago Gimeno) [#713](https://github.com/nodesource/nsolid/pull/713)
* \[[`4571a71377`](https://github.com/nodesource/nsolid/commit/4571a71377)] - **lib,src,agents**: escape telemetry JSON strings (Santiago Gimeno) [#630](https://github.com/nodesource/nsolid/pull/630)
* \[[`e0004c42be`](https://github.com/nodesource/nsolid/commit/e0004c42be)] - **src**: fix continuous profiler loop affinity (Santiago Gimeno) [#750](https://github.com/nodesource/nsolid/pull/750)
* \[[`f9d6342225`](https://github.com/nodesource/nsolid/commit/f9d6342225)] - **src**: flush telemetry queues before exit hooks (Santiago Gimeno) [#732](https://github.com/nodesource/nsolid/pull/732)
* \[[`8d98d26459`](https://github.com/nodesource/nsolid/commit/8d98d26459)] - **src**: pass the thread name with the span start (Santiago Gimeno) [#727](https://github.com/nodesource/nsolid/pull/727)
* \[[`ecc3266666`](https://github.com/nodesource/nsolid/commit/ecc3266666)] - **src**: avoid std::function in TSList::for\_each (Santiago Gimeno) [#725](https://github.com/nodesource/nsolid/pull/725)
* \[[`8f735f9bec`](https://github.com/nodesource/nsolid/commit/8f735f9bec)] - **src**: avoid per-iteration work in LRUMap::clean (Santiago Gimeno) [#725](https://github.com/nodesource/nsolid/pull/725)
* \[[`9077bede51`](https://github.com/nodesource/nsolid/commit/9077bede51)] - **src**: schedule DispatchQueue runs once (Santiago Gimeno) [#725](https://github.com/nodesource/nsolid/pull/725)
* \[[`bc3ecb52ee`](https://github.com/nodesource/nsolid/commit/bc3ecb52ee)] - **src**: stop OpenSSL global cleanup at exit (Santiago Gimeno) [#724](https://github.com/nodesource/nsolid/pull/724)
* \[[`a89184ab79`](https://github.com/nodesource/nsolid/commit/a89184ab79)] - **src**: reset heap profile callbacks on their thread (Santiago Gimeno) [#720](https://github.com/nodesource/nsolid/pull/720)
* \[[`e94aba036d`](https://github.com/nodesource/nsolid/commit/e94aba036d)] - **src**: generate tracing IDs per realm (Santiago Gimeno) [#718](https://github.com/nodesource/nsolid/pull/718)
* \[[`6db709c5cc`](https://github.com/nodesource/nsolid/commit/6db709c5cc)] - **src**: correlate logs with the active span (Santiago Gimeno) [#661](https://github.com/nodesource/nsolid/pull/661)
* \[[`23a597b68b`](https://github.com/nodesource/nsolid/commit/23a597b68b)] - **src**: add HTTP latency histogram aggregation (Santiago Gimeno) [#431](https://github.com/nodesource/nsolid/pull/431)
* \[[`bef13d09d0`](https://github.com/nodesource/nsolid/commit/bef13d09d0)] - **src,agents**: silence runtime/references on 22.x (Santiago Gimeno) [#754](https://github.com/nodesource/nsolid/pull/754)
* \[[`830473f0ee`](https://github.com/nodesource/nsolid/commit/830473f0ee)] - **src,agents**: add GC latency histograms (Santiago Gimeno) [#610](https://github.com/nodesource/nsolid/pull/610)
* \[[`454d4b5879`](https://github.com/nodesource/nsolid/commit/454d4b5879)] - **src,agents,deps**: fix heap snapshot policies (Bryce Baril) [nodesource/nsolid-private#127](https://github.com/nodesource/nsolid-private/pull/127)
* \[[`b96ad841b6`](https://github.com/nodesource/nsolid/commit/b96ad841b6)] - **src,agents,lib**: recheck heap snapshot policies (Bryce Baril) [nodesource/nsolid-private#127](https://github.com/nodesource/nsolid-private/pull/127)
* \[[`bb99cbf03d`](https://github.com/nodesource/nsolid/commit/bb99cbf03d)] - **src,lib**: preserve span timestamp precision (Santiago Gimeno) [#707](https://github.com/nodesource/nsolid/pull/707)
* \[[`362b6c3bc8`](https://github.com/nodesource/nsolid/commit/362b6c3bc8)] - **src,lib,agents**: fix timestamp drift after suspend (Santiago Gimeno) [#707](https://github.com/nodesource/nsolid/pull/707)
* \[[`d15189cfbc`](https://github.com/nodesource/nsolid/commit/d15189cfbc)] - **src,lib,agents**: add DNS latency histograms (Santiago Gimeno) [#610](https://github.com/nodesource/nsolid/pull/610)
* \[[`106d743596`](https://github.com/nodesource/nsolid/commit/106d743596)] - **src,test**: set up exit handlers for every startup (Bryce Baril) [#573](https://github.com/nodesource/nsolid/pull/573)
* \[[`fad75f17f7`](https://github.com/nodesource/nsolid/commit/fad75f17f7)] - **src,test**: abort if the watchdog cannot start (Bryce Baril) [#573](https://github.com/nodesource/nsolid/pull/573)
* \[[`1634b3fe40`](https://github.com/nodesource/nsolid/commit/1634b3fe40)] - **src,test**: end an abort even when stderr blocks (Bryce Baril) [#573](https://github.com/nodesource/nsolid/pull/573)
* \[[`113678a536`](https://github.com/nodesource/nsolid/commit/113678a536)] - **test**: drop duplicate zmq profile and tracing tests (Santiago Gimeno) [#754](https://github.com/nodesource/nsolid/pull/754)
* \[[`0b52faf640`](https://github.com/nodesource/nsolid/commit/0b52faf640)] - **test**: define sleepSync locally in blocked-loop test (Santiago Gimeno) [#754](https://github.com/nodesource/nsolid/pull/754)
* \[[`766d629d2d`](https://github.com/nodesource/nsolid/commit/766d629d2d)] - **test**: use v22 async context frame flag names (Santiago Gimeno) [#754](https://github.com/nodesource/nsolid/pull/754)
* \[[`6903c558bb`](https://github.com/nodesource/nsolid/commit/6903c558bb)] - **test**: allow heap sampling duration tolerance (Santiago Gimeno) [#709](https://github.com/nodesource/nsolid/pull/709)
* \[[`b47b74b164`](https://github.com/nodesource/nsolid/commit/b47b74b164)] - **test**: fix tracing binding and fast-call checks (Santiago Gimeno) [#745](https://github.com/nodesource/nsolid/pull/745)
* \[[`8163f941dd`](https://github.com/nodesource/nsolid/commit/8163f941dd)] - **test**: fix flaky agent tests (Bryce Baril) [#696](https://github.com/nodesource/nsolid/pull/696)
* \[[`66518d7ac9`](https://github.com/nodesource/nsolid/commit/66518d7ac9)] - **test**: initialize config for OTLP vendor metrics (Santiago Gimeno) [#668](https://github.com/nodesource/nsolid/pull/668)
* \[[`51fa0ba4d0`](https://github.com/nodesource/nsolid/commit/51fa0ba4d0)] - **test**: keep stderr assertions in the exit callback (Bryce Baril) [#573](https://github.com/nodesource/nsolid/pull/573)
* \[[`fcab8f4cc0`](https://github.com/nodesource/nsolid/commit/fcab8f4cc0)] - **test**: allow for command stream backoff in the client certificate tests (Bryce Baril) [#574](https://github.com/nodesource/nsolid/pull/574)
* \[[`49e71cff90`](https://github.com/nodesource/nsolid/commit/49e71cff90)] - **test**: wait for gRPC's own error about an unreadable client key (Bryce Baril) [#574](https://github.com/nodesource/nsolid/pull/574)
* \[[`2dc034b349`](https://github.com/nodesource/nsolid/commit/2dc034b349)] - **test**: add http.route integration coverage (Santiago Gimeno) [#431](https://github.com/nodesource/nsolid/pull/431)
* \[[`9f89df340a`](https://github.com/nodesource/nsolid/commit/9f89df340a)] - **test**: cover HTTP latency histogram metrics (Santiago Gimeno) [#431](https://github.com/nodesource/nsolid/pull/431)
* \[[`dd22c22a8e`](https://github.com/nodesource/nsolid/commit/dd22c22a8e)] - **tools**: allow affected statements in OpenVEX (Santiago Gimeno) [#754](https://github.com/nodesource/nsolid/pull/754)
* \[[`99c1a36888`](https://github.com/nodesource/nsolid/commit/99c1a36888)] - **tools**: run the Python tool tests in CI (Bryce Baril) [#696](https://github.com/nodesource/nsolid/pull/696)
* \[[`ae1b370254`](https://github.com/nodesource/nsolid/commit/ae1b370254)] - **vex**: record npm's tar, glob and minimatch findings (Santiago Gimeno) [#754](https://github.com/nodesource/nsolid/pull/754)

## 2026-11-11, Version 22.23.5-nsolid-v6.3.10 'Jod'

### Commits

* \[[`86f125454c`](https://github.com/nodesource/nsolid/commit/86f125454c)] - Merge tag 'v22.23.5' into node-v22.23.5-nsolid-v6.3.10-release (RafaelGSS) [#677](https://github.com/nodesource/nsolid/pull/677)
* \[[`c567ccca67`](https://github.com/nodesource/nsolid/commit/c567ccca67)] - **agents**: bound StatsD send queue processing (Santiago Gimeno) [#632](https://github.com/nodesource/nsolid/pull/632)
* \[[`704a4fc624`](https://github.com/nodesource/nsolid/commit/704a4fc624)] - **agents**: fix OTLP gRPC endpoint security (Santiago Gimeno) [#628](https://github.com/nodesource/nsolid/pull/628)
* \[[`7c77abd25f`](https://github.com/nodesource/nsolid/commit/7c77abd25f)] - **agents**: fix gRPC ownership after auth failures (Santiago Gimeno) [#627](https://github.com/nodesource/nsolid/pull/627)
* \[[`9302087ccf`](https://github.com/nodesource/nsolid/commit/9302087ccf)] - **deps**: cap the minimatch \*\*/.. split pass (Bryce Baril) [#672](https://github.com/nodesource/nsolid/pull/672)
* \[[`4a2c57c292`](https://github.com/nodesource/nsolid/commit/4a2c57c292)] - **(CVE-2026-118764)** **deps**: fix CVE-2026-118764 in minimatch (Bryce Baril) [#672](https://github.com/nodesource/nsolid/pull/672)
* \[[`eef72d4cf3`](https://github.com/nodesource/nsolid/commit/eef72d4cf3)] - **(CVE-2026-118764)** **deps**: fix CVE-2026-118764 in npm minimatch (Bryce Baril) [#672](https://github.com/nodesource/nsolid/pull/672)
* \[[`2b7ee7ef7d`](https://github.com/nodesource/nsolid/commit/2b7ee7ef7d)] - **(CVE-2026-111997)** **deps**: update npm ip-address\@10.7.4 (Bryce Baril) [#672](https://github.com/nodesource/nsolid/pull/672)
* \[[`774cf19af4`](https://github.com/nodesource/nsolid/commit/774cf19af4)] - **http2**: avoid overflowing ALTSVC buffers (Matteo Collina) [#677](https://github.com/nodesource/nsolid/pull/677)
* \[[`c11513274a`](https://github.com/nodesource/nsolid/commit/c11513274a)] - **lib**: restore jsdoc lint directives on 22.x (Bryce Baril) [#672](https://github.com/nodesource/nsolid/pull/672)
* \[[`107ddbccd5`](https://github.com/nodesource/nsolid/commit/107ddbccd5)] - **lib,src,agents**: escape telemetry JSON strings (Santiago Gimeno) [#630](https://github.com/nodesource/nsolid/pull/630)
* \[[`c71c5c5d57`](https://github.com/nodesource/nsolid/commit/c71c5c5d57)] - **test**: adapt the backported tests to 22.x (Bryce Baril) [#677](https://github.com/nodesource/nsolid/pull/677)
* \[[`8529df18bd`](https://github.com/nodesource/nsolid/commit/8529df18bd)] - **vex**: add a statement for the joi finding (Bryce Baril) [#672](https://github.com/nodesource/nsolid/pull/672)
* \[[`4a056d93f8`](https://github.com/nodesource/nsolid/commit/4a056d93f8)] - **vex**: update the minimatch statement (Bryce Baril) [#672](https://github.com/nodesource/nsolid/pull/672)
* \[[`a2b912e8d5`](https://github.com/nodesource/nsolid/commit/a2b912e8d5)] - **vex**: don't pin HdrHistogram's version (Bryce Baril) [#672](https://github.com/nodesource/nsolid/pull/672)
* \[[`f40b6d8163`](https://github.com/nodesource/nsolid/commit/f40b6d8163)] - **vex**: stop pinning the sigstore statements to 6.3.6 (Bryce Baril) [#672](https://github.com/nodesource/nsolid/pull/672)
* \[[`f19680413f`](https://github.com/nodesource/nsolid/commit/f19680413f)] - **vex**: record scanner findings that don't affect N|Solid (Bryce Baril) [#672](https://github.com/nodesource/nsolid/pull/672)

## 2026-10-22, Version 22.23.4-nsolid-v6.3.9 'Jod'

### Commits

* \[[`08c6a4edd0`](https://github.com/nodesource/nsolid/commit/08c6a4edd0)] - Merge tag 'v22.23.4' into node-v22.23.4-nsolid-v6.3.9-release (Santiago Gimeno) [#617](https://github.com/nodesource/nsolid/pull/617)
* \[[`f7398bc92b`](https://github.com/nodesource/nsolid/commit/f7398bc92b)] - **agents**: avoid empty strings in StatsD sends (Santiago Gimeno) [#603](https://github.com/nodesource/nsolid/pull/603)
* \[[`1d34c90205`](https://github.com/nodesource/nsolid/commit/1d34c90205)] - **agents**: fix StatsD worker bindings (Santiago Gimeno) [#603](https://github.com/nodesource/nsolid/pull/603)
* \[[`3bbbf06813`](https://github.com/nodesource/nsolid/commit/3bbbf06813)] - **agents**: correct gRPC size limit comment (Santiago Gimeno) [#602](https://github.com/nodesource/nsolid/pull/602)
* \[[`fce51b4167`](https://github.com/nodesource/nsolid/commit/fce51b4167)] - **agents**: bound StatsD UDP address retries (Santiago Gimeno) [#599](https://github.com/nodesource/nsolid/pull/599)
* \[[`4747e27d94`](https://github.com/nodesource/nsolid/commit/4747e27d94)] - **(CVE-2026-93748)** **deps**: update npm http-cache-semantics\@4.3.0 (Santiago Gimeno) [#617](https://github.com/nodesource/nsolid/pull/617)
* \[[`a3abdb1919`](https://github.com/nodesource/nsolid/commit/a3abdb1919)] - **deps**: add support for exporting Summary via OTLP (Santiago Gimeno) [#572](https://github.com/nodesource/nsolid/pull/572)
* \[[`37049d9d90`](https://github.com/nodesource/nsolid/commit/37049d9d90)] - **deps**: update opentelemetry-cpp to 1.29.0 (Santiago Gimeno) [#572](https://github.com/nodesource/nsolid/pull/572)
* \[[`3ae867497d`](https://github.com/nodesource/nsolid/commit/3ae867497d)] - **deps**: update grpc to 1.84.0 (Santiago Gimeno) [#567](https://github.com/nodesource/nsolid/pull/567)
* \[[`7b80d97b97`](https://github.com/nodesource/nsolid/commit/7b80d97b97)] - **deps**: update to protobuf 36.2 (Santiago Gimeno) [#568](https://github.com/nodesource/nsolid/pull/568)
* \[[`93bedefc1e`](https://github.com/nodesource/nsolid/commit/93bedefc1e)] - **doc**: document missing N|Solid environment vars (Santiago Gimeno) [#596](https://github.com/nodesource/nsolid/pull/596)
* \[[`ed9494a5b7`](https://github.com/nodesource/nsolid/commit/ed9494a5b7)] - **http**: fix server span completion on socket close (Santiago Gimeno) [#563](https://github.com/nodesource/nsolid/pull/563)
* \[[`56cb49a815`](https://github.com/nodesource/nsolid/commit/56cb49a815)] - **lib**: initialize worker tracing diagnostics (Santiago Gimeno) [#605](https://github.com/nodesource/nsolid/pull/605)
* \[[`6d304c9cfb`](https://github.com/nodesource/nsolid/commit/6d304c9cfb)] - **lib**: defer loading the OTEL context manager (Santiago Gimeno) [#571](https://github.com/nodesource/nsolid/pull/571)
* \[[`2b71d00568`](https://github.com/nodesource/nsolid/commit/2b71d00568)] - **lib,src**: align continuous profiling defaults (Santiago Gimeno) [#596](https://github.com/nodesource/nsolid/pull/596)
* \[[`21bb35d189`](https://github.com/nodesource/nsolid/commit/21bb35d189)] - **lib,test**: fix N|Solid environment handling (Santiago Gimeno) [#596](https://github.com/nodesource/nsolid/pull/596)
* \[[`9a2b1a448f`](https://github.com/nodesource/nsolid/commit/9a2b1a448f)] - **module**: fix package lookup for child tracking (Santiago Gimeno) [#608](https://github.com/nodesource/nsolid/pull/608)
* \[[`4e80bd93e5`](https://github.com/nodesource/nsolid/commit/4e80bd93e5)] - **src**: fix average event loop task metrics (Santiago Gimeno) [#595](https://github.com/nodesource/nsolid/pull/595)
* \[[`eb8684fb3b`](https://github.com/nodesource/nsolid/commit/eb8684fb3b)] - **src**: fix event loop metric time units (Santiago Gimeno) [#594](https://github.com/nodesource/nsolid/pull/594)
* \[[`2d96b11ddd`](https://github.com/nodesource/nsolid/commit/2d96b11ddd)] - **src**: avoid accessing EnvInst on Env destruction (Santiago Gimeno) [#468](https://github.com/nodesource/nsolid/pull/468)
* \[[`8b3fe21980`](https://github.com/nodesource/nsolid/commit/8b3fe21980)] - **src**: index pending spans by their OTel ID (Santiago Gimeno) [#605](https://github.com/nodesource/nsolid/pull/605)
* \[[`b147155e59`](https://github.com/nodesource/nsolid/commit/b147155e59)] - **test**: fix test-bootstrap-modules (Santiago Gimeno) [#607](https://github.com/nodesource/nsolid/pull/607)
* \[[`02f3b6ec02`](https://github.com/nodesource/nsolid/commit/02f3b6ec02)] - **test**: wait for tracing flags before acknowledging (Santiago Gimeno) [#606](https://github.com/nodesource/nsolid/pull/606)
* \[[`02028fbeb4`](https://github.com/nodesource/nsolid/commit/02028fbeb4)] - **(CVE-2026-93687)** **vex**: exempt ncm-ng braces advisory (CVE-2026-93687) (Minwoo Jung) [#615](https://github.com/nodesource/nsolid/pull/615)

## 2026-09-30, Version 22.23.3-nsolid-v6.3.8 'Jod'

### Commits

* \[[`27cd4177e3`](https://github.com/nodesource/nsolid/commit/27cd4177e3)] - **deps**: update minimatch brace-expansion\@5.0.12 (Santiago Gimeno)
* \[[`bcb07f9e62`](https://github.com/nodesource/nsolid/commit/bcb07f9e62)] - **deps**: update npm brace-expansion\@2.1.7 (Santiago Gimeno)
* \[[`c0ac195f06`](https://github.com/nodesource/nsolid/commit/c0ac195f06)] - **deps**: update npm ip-address\@10.7.2 (Santiago Gimeno)

## 2026-09-24, Version 22.23.3-nsolid-v6.3.7 'Jod'

### Commits

* \[[`39838a8681`](https://github.com/nodesource/nsolid/commit/39838a8681)] - Merge tag 'v22.23.3' into node-v22.23.3-nsolid-v6.3.7-release (Santiago Gimeno)
* \[[`d90a1903ef`](https://github.com/nodesource/nsolid/commit/d90a1903ef)] - **build**: package OpenVEX on Windows (Santiago Gimeno) [#540](https://github.com/nodesource/nsolid/pull/540)
* \[[`329df29046`](https://github.com/nodesource/nsolid/commit/329df29046)] - **build**: avoid regenerating VEX during install (Santiago Gimeno) [#540](https://github.com/nodesource/nsolid/pull/540)
* \[[`6033a557d8`](https://github.com/nodesource/nsolid/commit/6033a557d8)] - **deps**: support modern Windows curl configuration (Santiago Gimeno) [#542](https://github.com/nodesource/nsolid/pull/542)
* \[[`e9ae091cc4`](https://github.com/nodesource/nsolid/commit/e9ae091cc4)] - **deps**: update libcurl to 8.22.0 (Santiago Gimeno) [#529](https://github.com/nodesource/nsolid/pull/529)
* \[[`e4964f24b6`](https://github.com/nodesource/nsolid/commit/e4964f24b6)] - **deps**: update npm to postcss-selector-parser\@7.1.6 (Santiago Gimeno) [#530](https://github.com/nodesource/nsolid/pull/530)
* \[[`0d333465c0`](https://github.com/nodesource/nsolid/commit/0d333465c0)] - **deps**: fix CVE-2026-9496 in npm pacote (Santiago Gimeno) [#527](https://github.com/nodesource/nsolid/pull/527)
* \[[`65691395fb`](https://github.com/nodesource/nsolid/commit/65691395fb)] - **doc**: reword zero overhead as minimal overhead (teffcode)
* \[[`a419ae4825`](https://github.com/nodesource/nsolid/commit/a419ae4825)] - **doc**: wrap README lines to satisfy markdown lint (teffcode)
* \[[`faa594c180`](https://github.com/nodesource/nsolid/commit/faa594c180)] - **doc**: drop unused query from the npm plugin link (teffcode-ai)
* \[[`0706bbe685`](https://github.com/nodesource/nsolid/commit/0706bbe685)] - **doc**: use unversioned Windsurf marketplace link (teffcode-ai)
* \[[`36e16d7988`](https://github.com/nodesource/nsolid/commit/36e16d7988)] - **doc**: update README with runtime observability overview (teffcode-ai)
* \[[`ec95907839`](https://github.com/nodesource/nsolid/commit/ec95907839)] - **lib**: fix linting errors (Santiago Gimeno)
* \[[`8cb59f6c37`](https://github.com/nodesource/nsolid/commit/8cb59f6c37)] - **src**: improve TSList iteration and erase operations (Santiago Gimeno) [#517](https://github.com/nodesource/nsolid/pull/517)
* \[[`4eaef1d1f4`](https://github.com/nodesource/nsolid/commit/4eaef1d1f4)] - **tools**: add N|Solid OpenVEX exceptions (Santiago Gimeno) [#515](https://github.com/nodesource/nsolid/pull/515)
* \[[`ef8341ac5a`](https://github.com/nodesource/nsolid/commit/ef8341ac5a)] - **tools,test**: support versioned OpenVEX statements (Santiago Gimeno) [#528](https://github.com/nodesource/nsolid/pull/528)
* \[[`0fbf76a42c`](https://github.com/nodesource/nsolid/commit/0fbf76a42c)] - **vex**: add CVE-2026-48758 CVE-2026-48815 exceptions (Santiago Gimeno) [#526](https://github.com/nodesource/nsolid/pull/526)

## 2026-08-10, Version 22.23.2-nsolid-v6.3.6 'Jod'

### Commits

* \[[`eb8adbc501`](https://github.com/nodesource/nsolid/commit/eb8adbc501)] - **deps**: update npm ip-address\@10.5.0 (Santiago Gimeno)

## 2026-07-31, Version 22.23.2-nsolid-v6.3.5 'Jod'

### Commits

* \[[`2fd01b359d`](https://github.com/nodesource/nsolid/commit/2fd01b359d)] - **deps**: update minimatch to 10.2.6 (Santiago Gimeno)
* \[[`56021b72fb`](https://github.com/nodesource/nsolid/commit/56021b72fb)] - **deps**: update npm brace-expansion\@2.1.4 (Santiago Gimeno)
* \[[`8e6bd06ac9`](https://github.com/nodesource/nsolid/commit/8e6bd06ac9)] - **deps**: update npm tar\@7.5.22 (Santiago Gimeno)

## 2026-07-29, Version 22.23.2-nsolid-v6.3.4 'Jod'

### Commits

* \[[`aa3a2bc8b0`](https://github.com/nodesource/nsolid/commit/aa3a2bc8b0)] - Merge tag 'v22.23.2' into node-v22.23.2-nsolid-v6.3.4-release (Santiago Gimeno)

## 2026-07-22, Version 22.23.1-nsolid-v6.3.3 'Jod'

### Commits

* \[[`34972b9e90`](https://github.com/nodesource/nsolid/commit/34972b9e90)] - **agents**: fix statsdTags in reconfigure response (Santiago Gimeno) [#495](https://github.com/nodesource/nsolid/pull/495)
* \[[`09cecf29c4`](https://github.com/nodesource/nsolid/commit/09cecf29c4)] - **deps**: upgrade to ip-address\@10.2.0 (Santiago Gimeno)
* \[[`4239b2b709`](https://github.com/nodesource/nsolid/commit/4239b2b709)] - **deps**: upgrade to tar\@7.5.20 (Santiago Gimeno)
* \[[`cceb847a26`](https://github.com/nodesource/nsolid/commit/cceb847a26)] - **deps**: update libcurl to 8.21.0 (Santiago Gimeno) [#497](https://github.com/nodesource/nsolid/pull/497)
* \[[`0f61d1defe`](https://github.com/nodesource/nsolid/commit/0f61d1defe)] - **deps**: fix versions of minimatch & brace-expansion (Minwoo Jung)
* \[[`a0aee02543`](https://github.com/nodesource/nsolid/commit/a0aee02543)] - **test**: fix test-http-agent-keepalive again (Santiago Gimeno) [#488](https://github.com/nodesource/nsolid/pull/488)

## 2026-06-24, Version 22.23.1-nsolid-v6.3.2 'Jod'

### Commits

* \[[`b25a8b1101`](https://github.com/nodesource/nsolid/commit/b25a8b1101)] - Merge tag 'v22.23.1' into node-v22.23.1-nsolid-v6.3.2-release (RafaelGSS)

## 2026-06-18, Version 22.23.0-nsolid-v6.3.1 'Jod'

### Commits

* \[[`2a767bcae0`](https://github.com/nodesource/nsolid/commit/2a767bcae0)] - Merge tag 'v22.23.0' into node-v22.23.0-nsolid-v6.3.1-release (Santiago Gimeno)

## 2026-06-15, Version 22.22.3-nsolid-v6.3.0 'Jod'

### Commits

* \[[`b567973d66`](https://github.com/nodesource/nsolid/commit/b567973d66)] - Merge tag 'v22.22.3' into node-v22.22.3-nsolid-v6.3.0-release (Santiago Gimeno)
* \[[`32e25b1030`](https://github.com/nodesource/nsolid/commit/32e25b1030)] - **agents**: add nsolidVersion attr to metrics (Santiago Gimeno) [#477](https://github.com/nodesource/nsolid/pull/477)
* \[[`f6a7bbc822`](https://github.com/nodesource/nsolid/commit/f6a7bbc822)] - **agents**: add nsolid-version and add it to metadata (Santiago Gimeno) [#460](https://github.com/nodesource/nsolid/pull/460)
* \[[`264f379148`](https://github.com/nodesource/nsolid/commit/264f379148)] - **agents,lib,src,test**: add traceSampleRate support (Santiago Gimeno) [#430](https://github.com/nodesource/nsolid/pull/430)
* \[[`0d3993e422`](https://github.com/nodesource/nsolid/commit/0d3993e422)] - **deps**: update grpc to 1.80.0 (Santiago Gimeno) [#471](https://github.com/nodesource/nsolid/pull/471)
* \[[`ce94513452`](https://github.com/nodesource/nsolid/commit/ce94513452)] - **deps**: update libcurl to 8.20.0 (Santiago Gimeno) [#470](https://github.com/nodesource/nsolid/pull/470)
* \[[`1d96d6dee8`](https://github.com/nodesource/nsolid/commit/1d96d6dee8)] - **deps**: add support for exporting Summary via OTLP (Santiago Gimeno) [#422](https://github.com/nodesource/nsolid/pull/422)
* \[[`16965398fe`](https://github.com/nodesource/nsolid/commit/16965398fe)] - **deps**: update opentelemetry-cpp to 1.27.0 (Santiago Gimeno) [#422](https://github.com/nodesource/nsolid/pull/422)
* \[[`308e650a44`](https://github.com/nodesource/nsolid/commit/308e650a44)] - **deps**: update opentelemetry-cpp to 1.25.0 (Santiago Gimeno) [#422](https://github.com/nodesource/nsolid/pull/422)
* \[[`f7dee8c743`](https://github.com/nodesource/nsolid/commit/f7dee8c743)] - **deps**: update grpc to 1.78.1 (Santiago Gimeno) [#434](https://github.com/nodesource/nsolid/pull/434)
* \[[`e9e5a54516`](https://github.com/nodesource/nsolid/commit/e9e5a54516)] - **deps**: update libcurl to 8.19.0 (Santiago Gimeno) [#435](https://github.com/nodesource/nsolid/pull/435)
* \[[`292ab8927a`](https://github.com/nodesource/nsolid/commit/292ab8927a)] - **deps**: update to protobuf v34.0 (Santiago Gimeno) [#433](https://github.com/nodesource/nsolid/pull/433)
* \[[`6ea011376f`](https://github.com/nodesource/nsolid/commit/6ea011376f)] - **lib**: route saas asset APIs through grpc (Santiago Gimeno) [#460](https://github.com/nodesource/nsolid/pull/460)
* \[[`33b32bee2e`](https://github.com/nodesource/nsolid/commit/33b32bee2e)] - **lib,src**: autostart grpc agent for saas configs (Santiago Gimeno) [#460](https://github.com/nodesource/nsolid/pull/460)
* \[[`efcbf3f8de`](https://github.com/nodesource/nsolid/commit/efcbf3f8de)] - **src**: enrich OTLP metrics resource attributes (Santiago Gimeno) [#454](https://github.com/nodesource/nsolid/pull/454)
* \[[`a616cc755b`](https://github.com/nodesource/nsolid/commit/a616cc755b)] - **src,test**: add totalMem process metric (Santiago Gimeno) [#469](https://github.com/nodesource/nsolid/pull/469)
* \[[`73fa4b9a94`](https://github.com/nodesource/nsolid/commit/73fa4b9a94)] - **src,test**: preserve Latin1 strings in fastSpan APIs (Santiago Gimeno) [#450](https://github.com/nodesource/nsolid/pull/450)
* \[[`153e53bc80`](https://github.com/nodesource/nsolid/commit/153e53bc80)] - **test**: trim noisy grpc asset logging (Santiago Gimeno) [#460](https://github.com/nodesource/nsolid/pull/460)

## 2026-04-30, Version 22.22.2-nsolid-v6.2.4 'Jod'

### Commits

## 2026-04-28, Version 22.22.2-nsolid-v6.2.3 'Jod'

### Commits

* \[[`63249b0f1e`](https://github.com/nodesource/nsolid/commit/63249b0f1e)] - **deps**: tinyglobby\@0.2.16 (Santiago Gimeno) [#452](https://github.com/nodesource/nsolid/pull/452)
* \[[`f2da5fd9f9`](https://github.com/nodesource/nsolid/commit/f2da5fd9f9)] - **deps**: brace-expansion\@2.0.3 (Santiago Gimeno) [#452](https://github.com/nodesource/nsolid/pull/452)
* \[[`0c394bc1f8`](https://github.com/nodesource/nsolid/commit/0c394bc1f8)] - **deps**: bump ncm-ng to 2.9.8 (JungMinu) [#455](https://github.com/nodesource/nsolid/pull/455)
* \[[`5cefb87030`](https://github.com/nodesource/nsolid/commit/5cefb87030)] - **deps**: upgrade npm to 10.9.8 (npm team) [#457](https://github.com/nodesource/nsolid/pull/457)
* \[[`488b01e902`](https://github.com/nodesource/nsolid/commit/488b01e902)] - **lib**: fixes from previous bogus merge (Santiago Gimeno) [#452](https://github.com/nodesource/nsolid/pull/452)
* \[[`c9956126e9`](https://github.com/nodesource/nsolid/commit/c9956126e9)] - **lib,src,test**: fix race during tracing toggles (Santiago Gimeno) [#441](https://github.com/nodesource/nsolid/pull/441)
* \[[`fb925e15f5`](https://github.com/nodesource/nsolid/commit/fb925e15f5)] - **lib,test**: fix js linting issues (Santiago Gimeno) [#452](https://github.com/nodesource/nsolid/pull/452)
* \[[`ebece0ae56`](https://github.com/nodesource/nsolid/commit/ebece0ae56)] - **src**: fix cpp linting issues (Santiago Gimeno) [#452](https://github.com/nodesource/nsolid/pull/452)
* \[[`c43a8741e5`](https://github.com/nodesource/nsolid/commit/c43a8741e5)] - **src**: replace duplicate loop hook regs (Santiago Gimeno) [#444](https://github.com/nodesource/nsolid/pull/444)
* \[[`ee6cd8d8d7`](https://github.com/nodesource/nsolid/commit/ee6cd8d8d7)] - **test**: fix linting in test-nsolid-file-handle-count (Santiago Gimeno) [#441](https://github.com/nodesource/nsolid/pull/441)

## 2026-03-25, Version 22.22.2-nsolid-v6.2.2 'Jod'

### Commits

* \[[`db31ad3297`](https://github.com/nodesource/nsolid/commit/db31ad3297)] - Merge tag 'v22.22.2' into node-v22.22.2-nsolid-v6.2.2-release (Santiago Gimeno)

## 2026-03-02, Version 22.22.0-nsolid-v6.2.1 'Jod'

### Commits

* \[[`e32e4403fa`](https://github.com/nodesource/nsolid/commit/e32e4403fa)] - **agents**: fix http\_client percentile calculation (Santiago Gimeno) [#424](https://github.com/nodesource/nsolid/pull/424)
* \[[`e6447e7940`](https://github.com/nodesource/nsolid/commit/e6447e7940)] - **agents**: fix infinite recursion on \~CommandStream (Santiago Gimeno) [#412](https://github.com/nodesource/nsolid/pull/412)
* \[[`27e01121e6`](https://github.com/nodesource/nsolid/commit/27e01121e6)] - **agents**: on grpc add appVersion field to info msg (Santiago Gimeno) [#413](https://github.com/nodesource/nsolid/pull/413)
* \[[`2c19e370e0`](https://github.com/nodesource/nsolid/commit/2c19e370e0)] - **build**: avoid try/except inside a loop (Santiago Gimeno) [#419](https://github.com/nodesource/nsolid/pull/419)
* \[[`50218af606`](https://github.com/nodesource/nsolid/commit/50218af606)] - **deps**: update libcurl to 8.18.0 (Santiago Gimeno) [#407](https://github.com/nodesource/nsolid/pull/407)
* \[[`2cc12d2e4c`](https://github.com/nodesource/nsolid/commit/2cc12d2e4c)] - **deps**: update libsodium to 1.0.21 (Santiago Gimeno) [#408](https://github.com/nodesource/nsolid/pull/408)
* \[[`daa9b4d73e`](https://github.com/nodesource/nsolid/commit/daa9b4d73e)] - **test**: fix failing grpc agent otel tests (Santiago Gimeno) [#421](https://github.com/nodesource/nsolid/pull/421)
* \[[`31d62d2fed`](https://github.com/nodesource/nsolid/commit/31d62d2fed)] - **test**: fix flaky test-grpc-continuous-profile (Santiago Gimeno) [#418](https://github.com/nodesource/nsolid/pull/418)

## 2026-01-14, Version 22.22.0-nsolid-v6.2.0 'Jod'

### Commits

* \[[`f2ec4c986f`](https://github.com/nodesource/nsolid/commit/f2ec4c986f)] - Merge tag 'v22.22.0' into node-v22.22.0-nsolid-v6.2.0-release (Santiago Gimeno)
* \[[`45feced1be`](https://github.com/nodesource/nsolid/commit/45feced1be)] - **agents**: fix otel-cpp warning when setting creds (Santiago Gimeno)
* \[[`e8ca6d5b03`](https://github.com/nodesource/nsolid/commit/e8ca6d5b03)] - **agents**: increase gRPC timeout from 10 to 60 secs (Santiago Gimeno)
* \[[`acf760fee1`](https://github.com/nodesource/nsolid/commit/acf760fee1)] - **agents**: add option to dump grpc keylog file (Santiago Gimeno) [#406](https://github.com/nodesource/nsolid/pull/406)
* \[[`2264f16dff`](https://github.com/nodesource/nsolid/commit/2264f16dff)] - **deps**: update to protobuf v33.2 (Santiago Gimeno) [#398](https://github.com/nodesource/nsolid/pull/398)
* \[[`ba8b92c7a0`](https://github.com/nodesource/nsolid/commit/ba8b92c7a0)] - **deps**: update grpc to 1.76.0 (Santiago Gimeno) [#390](https://github.com/nodesource/nsolid/pull/390)
* \[[`c8b596228c`](https://github.com/nodesource/nsolid/commit/c8b596228c)] - **deps**: update to protobuf v33.0 (Santiago Gimeno) [#389](https://github.com/nodesource/nsolid/pull/389)
* \[[`3b17fecc1c`](https://github.com/nodesource/nsolid/commit/3b17fecc1c)] - **deps**: update libcurl to 8.17.0 (Santiago Gimeno) [#388](https://github.com/nodesource/nsolid/pull/388)
* \[[`84bdbbc864`](https://github.com/nodesource/nsolid/commit/84bdbbc864)] - **lib,src**: set default metrics interval to 5 secs (Santiago Gimeno)
* \[[`a5e0bf021a`](https://github.com/nodesource/nsolid/commit/a5e0bf021a)] - **src**: fix null pointer deref error in SetWeak cb (Santiago Gimeno)
* \[[`a62d486ae1`](https://github.com/nodesource/nsolid/commit/a62d486ae1)] - **src**: set name to nsolid threads (Santiago Gimeno) [#401](https://github.com/nodesource/nsolid/pull/401)
* \[[`3b569e8b2a`](https://github.com/nodesource/nsolid/commit/3b569e8b2a)] - **test**: add grpc tests testing TLS connections (Santiago Gimeno) [#406](https://github.com/nodesource/nsolid/pull/406)

## 2025-12-08, Version 22.21.1-nsolid-v6.1.1 'Jod'

### Commits

* \[[`7a22d5fcca`](https://github.com/nodesource/nsolid/commit/7a22d5fcca)] - **deps**: update to glob\@10.5.0 in npm (Santiago Gimeno)

## 2025-12-02, Version 22.21.1-nsolid-v6.1.0 'Jod'

### Commits

* \[[`efb9e0c8af`](https://github.com/nodesource/nsolid/commit/efb9e0c8af)] - **agents**: add runtime control for asset collection (Santiago Gimeno) [#377](https://github.com/nodesource/nsolid/pull/377)

## 2025-10-29, Version 22.21.1-nsolid-v6.0.2 'Jod'

### Commits

* \[[`76e7b850b1`](https://github.com/nodesource/nsolid/commit/76e7b850b1)] - **agents**: improve debug logging and fix win crash (Santiago Gimeno) [#376](https://github.com/nodesource/nsolid/pull/376)
* \[[`b4449eefdd`](https://github.com/nodesource/nsolid/commit/b4449eefdd)] - **agents**: guard StartWritesDone() in grpc streams (Santiago Gimeno) [#379](https://github.com/nodesource/nsolid/pull/379)
* \[[`f1f29831de`](https://github.com/nodesource/nsolid/commit/f1f29831de)] - **build,deps**: add v8 patch management system (Santiago Gimeno) [#381](https://github.com/nodesource/nsolid/pull/381)
* \[[`25ec327a61`](https://github.com/nodesource/nsolid/commit/25ec327a61)] - **deps**: add missing files to grpc and curl gyp files (Santiago Gimeno) [#380](https://github.com/nodesource/nsolid/pull/380)
* \[[`4841cdbd1f`](https://github.com/nodesource/nsolid/commit/4841cdbd1f)] - **deps**: add missing source file to libcurl gyp (Santiago Gimeno)
* \[[`308fb1748f`](https://github.com/nodesource/nsolid/commit/308fb1748f)] - **deps**: add support for exporting Summary via OTLP (Santiago Gimeno) [#371](https://github.com/nodesource/nsolid/pull/371)
* \[[`a08b35806d`](https://github.com/nodesource/nsolid/commit/a08b35806d)] - **deps**: update opentelemetry-cpp to 1.23.0 (Santiago Gimeno) [#371](https://github.com/nodesource/nsolid/pull/371)
* \[[`9aad7d18dd`](https://github.com/nodesource/nsolid/commit/9aad7d18dd)] - **deps**: update libcurl to 8.16.0 (Santiago Gimeno) [#370](https://github.com/nodesource/nsolid/pull/370)
* \[[`3ad39da1d1`](https://github.com/nodesource/nsolid/commit/3ad39da1d1)] - **deps**: update grpc to 1.75.0 (Santiago Gimeno) [#369](https://github.com/nodesource/nsolid/pull/369)
* \[[`9595fa4695`](https://github.com/nodesource/nsolid/commit/9595fa4695)] - **doc**: explain NSOLID\_DISABLE\_PACKAGE\_SCAN better (Santiago Gimeno) [#362](https://github.com/nodesource/nsolid/pull/362)
* \[[`b6416a9ca9`](https://github.com/nodesource/nsolid/commit/b6416a9ca9)] - **src**: clamp idle time to avoid underflow in metrics (Santiago Gimeno) [#372](https://github.com/nodesource/nsolid/pull/372)
* \[[`60c5c58e76`](https://github.com/nodesource/nsolid/commit/60c5c58e76)] - **test**: fix flaky test-grpc-packages (Santiago Gimeno) [#368](https://github.com/nodesource/nsolid/pull/368)

## 2025-09-17, Version 22.18.0-nsolid-v6.0.1 'Jod'

### Commits

* \[[`ae1497da1a`](https://github.com/nodesource/nsolid/commit/ae1497da1a)] - **src**: allow missing process title in metrics update (Santiago Gimeno) [#364](https://github.com/nodesource/nsolid/pull/364)
* \[[`bd5af31a72`](https://github.com/nodesource/nsolid/commit/bd5af31a72)] - **src**: handle nameless user @ ProcessMetrics::Update (Santiago Gimeno) [#364](https://github.com/nodesource/nsolid/pull/364)

## 2025-08-27, Version 22.18.0-nsolid-v6.0.0 'Jod'

### Commits

* \[[`f4e314ce8a`](https://github.com/nodesource/nsolid/commit/f4e314ce8a)] - **deps**: bump nsolid-cli to solve vulnerabilities (Minwoo) [nodesource/nsolid-private#14](https://github.com/nodesource/nsolid-private/pull/14)
* \[[`584631271d`](https://github.com/nodesource/nsolid/commit/584631271d)] - **lib**: only use gRPC to connect to SaaS (Santiago Gimeno) [#354](https://github.com/nodesource/nsolid/pull/354)
* \[[`240a1cfa0e`](https://github.com/nodesource/nsolid/commit/240a1cfa0e)] - **deps**: update grpc to 1.74.0 (Santiago Gimeno) [#350](https://github.com/nodesource/nsolid/pull/350)
* \[[`97fb076e1d`](https://github.com/nodesource/nsolid/commit/97fb076e1d)] - **deps**: add support for exporting Summary via OTLP (Santiago Gimeno) [#345](https://github.com/nodesource/nsolid/pull/345)
* \[[`d864541b46`](https://github.com/nodesource/nsolid/commit/d864541b46)] - **deps**: update to opentelemetry 1.22.0 (Santiago Gimeno) [#345](https://github.com/nodesource/nsolid/pull/345)
* \[[`01455a73c7`](https://github.com/nodesource/nsolid/commit/01455a73c7)] - **agents**: enable compression in GrpcAgent (Santiago Gimeno) [#346](https://github.com/nodesource/nsolid/pull/346)
* \[[`5c46fff446`](https://github.com/nodesource/nsolid/commit/5c46fff446)] - **build**: real fix for test-grpc-packages (Santiago Gimeno) [#353](https://github.com/nodesource/nsolid/pull/353)
* \[[`ef5a0be2c0`](https://github.com/nodesource/nsolid/commit/ef5a0be2c0)] - **deps**: update protobuf to 32.0 (Santiago Gimeno) [#356](https://github.com/nodesource/nsolid/pull/356)
* \[[`cd19746412`](https://github.com/nodesource/nsolid/commit/cd19746412)] - **build,deps,src**: bring back v8 abseil-cpp (Santiago Gimeno) [#349](https://github.com/nodesource/nsolid/pull/349)
* \[[`7cd022975a`](https://github.com/nodesource/nsolid/commit/7cd022975a)] - **agents**: fix crash accessing cont prof queue (Santiago Gimeno) [#348](https://github.com/nodesource/nsolid/pull/348)
* \[[`766a071519`](https://github.com/nodesource/nsolid/commit/766a071519)] - **build,test**: make test-grpc-packages pass again (Santiago Gimeno) [#352](https://github.com/nodesource/nsolid/pull/352)
* \[[`ce20cc639c`](https://github.com/nodesource/nsolid/commit/ce20cc639c)] - **tools**: fix linting in update-protobuf.sh updater (Santiago Gimeno) [#347](https://github.com/nodesource/nsolid/pull/347)
* \[[`b22a61cc32`](https://github.com/nodesource/nsolid/commit/b22a61cc32)] - **src**: add fast api call to get spanId and traceId (Santiago Gimeno) [#284](https://github.com/nodesource/nsolid/pull/284)
* \[[`2624b5265e`](https://github.com/nodesource/nsolid/commit/2624b5265e)] - **src**: add fast api calls to push span strings (Santiago Gimeno) [#289](https://github.com/nodesource/nsolid/pull/289)
* \[[`eb73b40d2b`](https://github.com/nodesource/nsolid/commit/eb73b40d2b)] - **deps**: update grpc to 1.73.1 (Santiago Gimeno) [#324](https://github.com/nodesource/nsolid/pull/324)
* \[[`12646bdcc7`](https://github.com/nodesource/nsolid/commit/12646bdcc7)] - **deps**: update protobuf to 31.1 (Santiago Gimeno) [#325](https://github.com/nodesource/nsolid/pull/325)
* \[[`35b0fc4115`](https://github.com/nodesource/nsolid/commit/35b0fc4115)] - **deps**: update libcurl to 8.15.0 (Santiago Gimeno) [#323](https://github.com/nodesource/nsolid/pull/323)
* \[[`2492fc848c`](https://github.com/nodesource/nsolid/commit/2492fc848c)] - **tools**: add script to regenerate protofiles (Santiago Gimeno) [#326](https://github.com/nodesource/nsolid/pull/326)
* \[[`308046b5ab`](https://github.com/nodesource/nsolid/commit/308046b5ab)] - **src**: add batching options to AsyncTSQueue (Santiago Gimeno) [#319](https://github.com/nodesource/nsolid/pull/319)
* \[[`6b1737fbb3`](https://github.com/nodesource/nsolid/commit/6b1737fbb3)] - **src**: optimize async notifications in enqueue (Santiago Gimeno) [#318](https://github.com/nodesource/nsolid/pull/318)
* \[[`4ba885fcfa`](https://github.com/nodesource/nsolid/commit/4ba885fcfa)] - **src**: add batched support callback in AsyncTSQueue (Santiago Gimeno) [#312](https://github.com/nodesource/nsolid/pull/312)
* \[[`c13354ceef`](https://github.com/nodesource/nsolid/commit/c13354ceef)] - **deps**: build opentelemetry-cpp with c++20 (Santiago Gimeno) [#292](https://github.com/nodesource/nsolid/pull/292)
* \[[`dd81b6d51c`](https://github.com/nodesource/nsolid/commit/dd81b6d51c)] - **deps**: update protobuf to 30.2 and grpc to 1.72.0 (Santiago Gimeno) [#303](https://github.com/nodesource/nsolid/pull/303)
* \[[`bbf0d547c9`](https://github.com/nodesource/nsolid/commit/bbf0d547c9)] - **deps**: add support for exporting Summary via OTLP (Santiago Gimeno) [#322](https://github.com/nodesource/nsolid/pull/322)
* \[[`76f28383f2`](https://github.com/nodesource/nsolid/commit/76f28383f2)] - **deps**: update opentelemetry-cpp to 1.21.0 (Santiago Gimeno) [#322](https://github.com/nodesource/nsolid/pull/322)
* \[[`a0a2c709b2`](https://github.com/nodesource/nsolid/commit/a0a2c709b2)] - **agents**: optimize span collector message sending (Santiago Gimeno) [#287](https://github.com/nodesource/nsolid/pull/287)
* \[[`63ce33e873`](https://github.com/nodesource/nsolid/commit/63ce33e873)] - **src**: fix thread-safety issues @ ContinuousProfiler (Santiago Gimeno) [#309](https://github.com/nodesource/nsolid/pull/309)
* \[[`dcb7e63c3d`](https://github.com/nodesource/nsolid/commit/dcb7e63c3d)] - **deps**: update json to 3.12.0 (Santiago Gimeno) [#308](https://github.com/nodesource/nsolid/pull/308)
* \[[`0d88dde546`](https://github.com/nodesource/nsolid/commit/0d88dde546)] - **deps**: update libcurl to 8.13.0 (Santiago Gimeno) [#307](https://github.com/nodesource/nsolid/pull/307)
* \[[`d4cd85149f`](https://github.com/nodesource/nsolid/commit/d4cd85149f)] - **src**: store hasEbpfSupport metadata in info.proto (RafaelGSS) [#290](https://github.com/nodesource/nsolid/pull/290)
* \[[`6d8741c4f2`](https://github.com/nodesource/nsolid/commit/6d8741c4f2)] - **agents**: support `contCpuProfile` command in the GRPC interface (Juan José Arboleda) [#297](https://github.com/nodesource/nsolid/pull/297)
* \[[`4ae31aebaf`](https://github.com/nodesource/nsolid/commit/4ae31aebaf)] - **agents**: fix cont profiling timestamp calculation (Santiago Gimeno) [#302](https://github.com/nodesource/nsolid/pull/302)
* \[[`dab3bc6326`](https://github.com/nodesource/nsolid/commit/dab3bc6326)] - **test**: add gRPC continuous profiling tests (Santiago Gimeno) [#282](https://github.com/nodesource/nsolid/pull/282)
* \[[`4bb1a08bc8`](https://github.com/nodesource/nsolid/commit/4bb1a08bc8)] - **agents**: add continuous profiling to gRPC agent (Santiago Gimeno) [#282](https://github.com/nodesource/nsolid/pull/282)
* \[[`8de82b1c3c`](https://github.com/nodesource/nsolid/commit/8de82b1c3c)] - **agents**: grow AssetStream to support cont profiling (Santiago Gimeno) [#282](https://github.com/nodesource/nsolid/pull/282)
* \[[`24621190c1`](https://github.com/nodesource/nsolid/commit/24621190c1)] - **agents**: add ExportContinuousProfile rpc (Santiago Gimeno) [#282](https://github.com/nodesource/nsolid/pull/282)
* \[[`c08fd673e0`](https://github.com/nodesource/nsolid/commit/c08fd673e0)] - **test**: add continuous profiling configuration tests (Santiago Gimeno) [#282](https://github.com/nodesource/nsolid/pull/282)
* \[[`ddc7c6b190`](https://github.com/nodesource/nsolid/commit/ddc7c6b190)] - **src**: integrate ContinuousProfiler with EnvList (Santiago Gimeno) [#282](https://github.com/nodesource/nsolid/pull/282)
* \[[`4cda17781c`](https://github.com/nodesource/nsolid/commit/4cda17781c)] - **lib**: add continuous CPU profiling configuration (Santiago Gimeno) [#282](https://github.com/nodesource/nsolid/pull/282)
* \[[`90409488ff`](https://github.com/nodesource/nsolid/commit/90409488ff)] - **src**: implement ContinuousProfiler class (Santiago Gimeno) [#282](https://github.com/nodesource/nsolid/pull/282)
