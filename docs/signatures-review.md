# Сигнатуры: проверка владельцем (PS5 12.60)

Сгенерировано `tools/catalog-scan/cli.mjs build`. Не править руками: правки — в
`data/signatures.overrides.json`, затем `build`. Проверенную на консоли сигнатуру пометить
`"verified": true` через override.

Как проверять: запустить приложение, открыть `http://<ip консоли>:<порт>/` (или FTP/telnet-клиентом),
отметить ✅/❌ и, если порт другой, вписать фактический.

## Low (не входят в ELF, пока не подтверждены): 28

| id | titleid / pm_id | порты | тип | URL | почему | OK? |
| --- | --- | --- | --- | --- | --- | --- |
| apazplayer | PPSA88127 | 8888/tcp | tcp |  | reviewed (stage C, Opus) from evidence |  |
| breath-of-the-wild-vr | PPSA98720 | 8080/tcp | http | http://{host}:8080/ | reviewed (stage C, Opus) from evidence |  |
| codex-ps5-prototype | PPSA99105 | 49322/tcp | tcp |  | reviewed (stage C, Opus) from evidence |  |
| machete-ai-studio | PPSA99699 | 7860/tcp | http | http://{host}:7860/ | reviewed (stage C, Opus) from evidence |  |
| mihawkos | PPSA99170 | 6767/tcp | http | http://{host}:6767/ | reviewed (stage C, Opus) from evidence |  |
| opennow-ps5 | PPSA99082 | 8711/tcp | http | http://{host}:8711/ | reviewed (stage C, Opus) from evidence |  |
| orbit-play-ps5 | orbit-play-ps5 | 34179/tcp | http | http://{host}:34179/ | reviewed (stage C, Opus) from evidence |  |
| orbit-store | PPSA99177 | 34177/tcp | http | http://{host}:34177/ | reviewed (stage C, Opus) from evidence |  |
| orion-media-center | PPSA99062 | 9062/tcp | http | http://{host}:9062/ | reviewed (stage C, Opus) from evidence |  |
| pcc-player-cloud-connect | PPSA99777 | 9123/tcp | tcp |  | reviewed (stage C, Opus) from evidence |  |
| prosperotv | PPSA99003 | 8888/tcp | tcp |  | reviewed (stage C, Opus) from evidence |  |
| ps5-center | PPSA99951 | 52372/tcp | http | http://{host}:52372/ | reviewed (stage C, Opus) from evidence |  |
| ps5-cleanup | PSCL00001 | 9100/tcp | http | http://{host}:9100/ | reviewed (stage C, Opus) from evidence |  |
| ps5-disk-space-analyzer | ps5-disk-space-analyzer | 8833/tcp | http | http://{host}:8833/ | reviewed (stage C, Opus) from evidence |  |
| ps5-dump-forge | ps5-dump-forge | 8095/tcp | http | http://{host}:8095/ | reviewed (stage C, Opus) from evidence |  |
| ps5-ecam | PPSA99360 | 8080/tcp | http | http://{host}:8080/ | reviewed (stage C, Opus) from evidence |  |
| ps5-pc-game-launcher | PPSA99587 | 9030/tcp | http | http://{host}:9030/ | reviewed (stage C, Opus) from evidence |  |
| ps5-smbd | ps5-smbd | 445/tcp | tcp |  | reviewed (stage C, Opus) from evidence |  |
| ps5buddy | PPSA83602 | 8443/tcp | http | http://{host}:8443/ | HTTPS |  |
| r-gie5 | PPSA99520 | 8085/tcp | http | http://{host}:8085/ | reviewed (stage C, Opus) from evidence |  |
| seeker | PPSA99477 | 2242/tcp | tcp |  | reviewed (stage C, Opus) from evidence |  |
| signal-companion | PPSA69426 | 9150/tcp | tcp |  | reviewed (stage C, Opus) from evidence |  |
| solanum | PPSA76526 | 8788/tcp | http | http://{host}:8788/ | reviewed (stage C, Opus) from evidence |  |
| tokenstation5 | PPSA99555 | 8081/tcp | http | http://{host}:8081/ | reviewed (stage C, Opus) from evidence |  |
| trinityxsx | PPSA83601 | 8361/tcp | http | http://{host}:8361/ | reviewed (stage C, Opus) from evidence |  |
| vitrine | PPSA99850 | 8730/tcp | http | http://{host}:8730/ | reviewed (stage C, Opus) from evidence |  |
| wheelpad | PPSA91290 | 47329/tcp | tcp |  | reviewed (stage C, Opus) from evidence |  |
| youtube-max-d | PPSA99991 | 8765/tcp | http | http://{host}:8765/ | reviewed (stage C, Opus) from evidence |  |

## Medium (входят в ELF, нужна проверка): 46

| id | titleid / pm_id | порты | тип | URL | почему | OK? |
| --- | --- | --- | --- | --- | --- | --- |
| alembic | PPSA99594 | 5940/tcp | http | http://{host}:5940/ | reviewed (stage C, Opus) from evidence |  |
| art-swap | PPSA99318 | 9118/tcp, 9117/tcp | http | http://{host}:9118/ | reviewed (stage C, Opus) from evidence |  |
| chiral-ftp | PPSA96024 | 2121/tcp, 2222/tcp | ftp | ftp://{host}:2121/ | reviewed (stage C, Opus) from evidence |  |
| cloud-play | PPSA99600 | 9055/tcp | http | http://{host}:9055/ | reviewed (stage C, Opus) from evidence |  |
| ftpsrv-drakmor | ftpsrv-drakmor | 2121/tcp | ftp | ftp://{host}:2121/ | reviewed (stage C, Opus) from evidence |  |
| fuckdlpsteam | PPSA98520 | 8095/tcp | http | http://{host}:8095/ | reviewed (stage C, Opus) from evidence |  |
| ghost-play | PPSA99461 | 8090/tcp | http | http://{host}:8090/ | reviewed (stage C, Opus) from evidence |  |
| ghost-stream | PPSA99460 | 9962/tcp, 9963/tcp | http | http://{host}:9962/ | reviewed (stage C, Opus) from evidence |  |
| gyroaim | PPSA99510 | 6080/tcp | http | http://{host}:6080/ | reviewed (stage C, Opus) from evidence |  |
| liveshell | liveshell | 9050/tcp | http | http://{host}:9050/ | reviewed (stage C, Opus) from evidence |  |
| machetesavegamemanager | PPSA99700 | 8383/tcp | http | http://{host}:8383/ | reviewed (stage C, Opus) from evidence |  |
| nanodns | nanodns | 53/udp | udp |  | reviewed (stage C, Opus) from evidence |  |
| neoenabler | neoenabler | 8765/tcp | http | http://{host}:8765/ | reviewed (stage C, Opus) from evidence |  |
| nuvio-max-d | PPSA99288 | 8088/tcp | http | http://{host}:8088/ | reviewed (stage C, Opus) from evidence |  |
| nuvio-pro | PPSA99996 | 4173/tcp | http | http://{host}:4173/ | reviewed (stage C, Opus) from evidence |  |
| nuvio-ps5 | PPSA99997 | 4173/tcp | http | http://{host}:4173/ | reviewed (stage C, Opus) from evidence |  |
| onionhen | onionhen | 12800/tcp, 1337/tcp, 9090/tcp, 9081/tcp | http | http://{host}:12800/ | etaHEN fork, ports inherited |  |
| openrct2-native-port | PPSA99728 | 9666/tcp | http | http://{host}:9666/ | reviewed (stage C, Opus) from evidence |  |
| photo-splat-vr | PPSA99770 | 8090/tcp | http | http://{host}:8090/ | reviewed (stage C, Opus) from evidence |  |
| pkg-manager | pkg-manager | 8844/tcp | http | http://{host}:8844/ | reviewed (stage C, Opus) from evidence |  |
| prospero-hi-fi | PPSA99287 | 8182/tcp | http | http://{host}:8182/ | reviewed (stage C, Opus) from evidence |  |
| prosperoai | PPSA99004 | 11434/tcp | http | http://{host}:11434/ | reviewed (stage C, Opus) from evidence |  |
| prosperosunshine | PPSA47989 | 47990/tcp | http | http://{host}:47990/ | Sunshine web UI is HTTPS |  |
| ps5-app-dumper | ps5-app-dumper | 8081/tcp | http | http://{host}:8081/ | reviewed (stage C, Opus) from evidence |  |
| ps5-backup-center | PPSA99950 | 52370/tcp | http | http://{host}:52370/ | reviewed (stage C, Opus) from evidence |  |
| ps5-exporter | ps5-exporter | 9100/tcp | http | http://{host}:9100/metrics | reviewed (stage C, Opus) from evidence |  |
| ps5-homeassistant | ps5-homeassistant | 9160/tcp | http | http://{host}:9160/ | reviewed (stage C, Opus) from evidence |  |
| ps5-volume-bridge | PPSA91085 | 8085/tcp | http | http://{host}:8085/ | reviewed (stage C, Opus) from evidence |  |
| ps5lm | PPSA99575 | 8081/tcp, 8090/tcp | http | http://{host}:8081/ | reviewed (stage C, Opus) from evidence |  |
| ps5lm-plus | PPSA99581 | 8081/tcp, 8082/tcp | http | http://{host}:8081/ | reviewed (stage C, Opus) from evidence |  |
| ps5nas | PPSA27360 | 8000/tcp | http | http://{host}:8000/ | reviewed (stage C, Opus) from evidence |  |
| ps5sd | PPSA99576 | 7860/tcp | http | http://{host}:7860/ | reviewed (stage C, Opus) from evidence |  |
| ps5sx2 | PPSA99203 | 8844/tcp | http | http://{host}:8844/ | reviewed (stage C, Opus) from evidence |  |
| ps5term | FAKE99260 | 2222/tcp | ssh |  | reviewed (stage C, Opus) from evidence |  |
| ps5upload-play | FAKE99261 | 9180/tcp | http | http://{host}:9180/ | reviewed (stage C, Opus) from evidence |  |
| ps64 | PPSA06464 | 8080/tcp | http | http://{host}:8080/ | reviewed (stage C, Opus) from evidence |  |
| psswanstation | PPSA99248 | 3311/tcp | http | http://{host}:3311/ | reviewed (stage C, Opus) from evidence |  |
| psteroid5 | PPSA77305 | 6161/tcp | http | http://{host}:6161/ | reviewed (stage C, Opus) from evidence |  |
| recompstore | PPSA92000 | 8380/tcp | http | http://{host}:8380/ | reviewed (stage C, Opus) from evidence |  |
| retroarch | PPSA99169 | 6769/tcp | http | http://{host}:6769/ | reviewed (stage C, Opus) from evidence |  |
| rommps | PPSA76677 | 8780/tcp | http | http://{host}:8780/ | reviewed (stage C, Opus) from evidence |  |
| shadowmountplus | shadowmountplus | 10101/tcp | http | http://{host}:10101/ | reviewed (stage C, Opus) from evidence |  |
| spot5 | PPSA99061 | 7864/tcp | http | http://{host}:7864/ | reviewed (stage C, Opus) from evidence |  |
| stremio-plus | PPSA74126 | 9029/tcp | http | http://{host}:9029/log | reviewed (stage C, Opus) from evidence |  |
| tubeblock | PPSA98260 | 8090/tcp | http | http://{host}:8090/ | reviewed (stage C, Opus) from evidence |  |
| webkit-autoloader-installer | webkit-autoloader-installer | 18181/tcp | http | http://{host}:18181/ | reviewed (stage C, Opus) from evidence |  |

## High (README + код): 27

Достаточно выборочной проверки.

| id | порты | URL |
| --- | --- | --- |
| bfpilot | 5905 | http://{host}:5905/ |
| breeze | 2878 | http://{host}:2878/ |
| cheatrunner | 9999 | http://{host}:9999/ |
| doom-native-port | 9666 | http://{host}:9666/ |
| elfldr | 9021, 9020 |  |
| etahen | 12800, 1337, 9090, 9081 | http://{host}:12800/ |
| fileden | 9923 | http://{host}:9923/ |
| ftpsrv | 2121 | ftp://{host}:2121/ |
| game-shop | 8750 | http://{host}:8750/ |
| garlic-savemgr | 8082 | http://{host}:8082/ |
| home-screen-manager | 9797 | http://{host}:9797/ |
| klogsrv | 3232 |  |
| leonida-ee | 1986, 47991 | http://{host}:1986/ |
| pc5 | 8125, 2125 | http://{host}:8125/ |
| playkaraoke | 8000 | http://{host}:8000/ |
| pldmgr | 8084 | http://{host}:8084/ |
| prefbar | 8998 | http://{host}:8998/ |
| ps4mount | 8770 | http://{host}:8770/ |
| ps5-web-file-manager | 8888 | http://{host}:8888/ |
| ps5mg | 7870 | http://{host}:7870/ |
| pshare | 9078 | http://{host}:9078/ |
| ripperps | 8790 | http://{host}:8790/ |
| shsrv | 2323 |  |
| torbox-downloader | 8089 | http://{host}:8089/ |
| transmission | 9091 | http://{host}:9091/transmission/web/ |
| vlc | 8080 | http://{host}:8080/ |
| websrv | 8080 | http://{host}:8080/ |

## Неразобранные неоднозначные записи (этап C): 42

- LAPY69432 EliVier Explorer: server-api-no-port
- PPSA39410 VITA5: server-api-no-port
- PPSA47770 Afterglow: server-api-no-port
- PPSA51855 fceuxs5: weak-ports-only
- PPSA52005 KamTape for PS5: server-api-no-port
- PPSA58201 Furry5ZX: server-api-no-port
- PPSA67670 PayLoader: server-api-no-port
- PPSA75837 Jewel Case: weak-ports-no-server
- PPSA77711 Stremio: weak-ports-only
- PPSA93442 XPS360: weak-ports-only
- PPSA93475 Prospero Disk: server-api-no-port
- PPSA97510 PSXS5: weak-ports-only
- PPSA98427 CD Player: server-api-no-port
- PPSA98510 SwanStationPS5: weak-ports-only
- PPSA98567 YmirPS5: weak-ports-only
- PPSA98642 YmirStation: weak-ports-only
- PPSA98643 TurboStation: weak-ports-only
- PPSA98645 MegaStation: weak-ports-only
- PPSA98646 CycleStation: weak-ports-only
- PPSA98647 RedStation: weak-ports-only
- PPSA98766 DriftCheck: server-api-no-port
- PPSA99000 ProsperoStore: server-api-no-port
- PPSA99001 ProsperoRadio (Fork): server-api-no-port
- PPSA99005 PS5 OpenGL Showcase: weak-ports-no-server
- PPSA99015 Media Player Classic PS5: weak-ports-only
- PPSA99025 reUndr (NFS: Underground): server-api-no-port
- PPSA99027 reUndr 2 (NFS: Underground 2): server-api-no-port
- PPSA99050 Homebrew UI Lab: server-api-no-port
- PPSA99051 Surround Sound Studio: server-api-no-port
- PPSA99060 EarthRitu: server-api-no-port
- PPSA99137 Garlic Save Companion: weak-ports-only
- PPSA99280 PSGopher: weak-ports-only
- PPSA99322 Geometry Wars 2: server-api-no-port
- PPSA99842 Trophy Manager: weak-ports-only
- PPSA99930 Forwarder Manager: weak-ports-only
- PPSA99995 Prospero Win: weak-ports-no-server
- PTDL00000 Torrent & DL: port-without-server-api
- ps-patch-system ps-patch-system: weak-ports-only
- pswloader PSWloader: server-api-no-port
- zftpd zftpd: many-ports
- ps5-web-browser-fullscreen ps5-web-browser-fullscreen: weak-ports-no-server
- welcomehubactivator WelcomeHubActivator: weak-ports-only
