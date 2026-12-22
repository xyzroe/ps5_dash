# Сигнатуры: проверка владельцем (PS5 12.60)

Сгенерировано `tools/catalog-scan/cli.mjs build`. Не править руками: правки — в
`data/signatures.overrides.json`, затем `build`. Проверенную на консоли сигнатуру пометить
`"verified": true` через override.

Всего 174, все входят в ELF. Опознаётся по: title 110, заголовку/телу 1,
баннеру 3, процессу 12, тихий порт 3. Только порт (в интерфейсе «возможно …»): 45.
Для таких полезнее всего прислать лог/state с запущенным приложением: title попадёт в сигнатуру.

Как проверять: запустить приложение, открыть `http://<ip консоли>:<порт>/` (или FTP/telnet-клиентом),
отметить ✅/❌ и, если порт другой, вписать фактический.

## Low (порт предположительный): 41

| id | titleid / pm_id | порты | тип | URL | опознание | почему | OK? |
| --- | --- | --- | --- | --- | --- | --- | --- |
| apazplayer | PPSA88127 | 8888/tcp | http | http://{host}:8888/ | title | reviewed (stage C, Opus) from evidence |  |
| breath-of-the-wild-vr | PPSA98720 | 8080/tcp | http | http://{host}:8080/ | — | reviewed (stage C, Opus) from evidence |  |
| chronicinjector |  | 9189/tcp | tcp |  | — | README.md:134 LAN port only with dev-remote; 9188 is loopback |  |
| codex-ps5-prototype | PPSA99105 | 49322/tcp | tcp |  | — | reviewed (stage C, Opus) from evidence |  |
| gta6-save-transfer |  | 9089/tcp | tcp |  | process | src/log.c:18 log stream |  |
| kabuki-ps5 |  | 38590/tcp | http | http://{host}:38590/ | title | docs/ARCHITECTURE.md:70 loopback protocol, not visible on the console address |  |
| kb-rpcs3 |  | 9078/tcp, 9079/tcp | tcp |  | — | tools/iohelper/main.c:41 helper of a game port |  |
| lineup |  | 9077/tcp | http | http://{host}:9077/ | — | app/api.js:10, probably loopback only |  |
| machete-ai-studio | PPSA99699 | 7860/tcp | http | http://{host}:7860/ | title | reviewed (stage C, Opus) from evidence |  |
| mariachii | PPSA99021 | 6546/tcp | tcp |  | — | reviewed (RECOG4) from evidence |  |
| mihawkos | PPSA99170 | 6767/tcp | http | http://{host}:6767/ | — | reviewed (stage C, Opus) from evidence |  |
| niakps5 |  | 19187/tcp | tcp |  | process | launch bridge; 10101 in the sources is the ShadowMount+ client |  |
| onionhen-mod |  | 9048/tcp | tcp |  | — | include/msg.hpp:125 control port |  |
| opennow-ps5 | PPSA99082 | 8711/tcp | http | http://{host}:8711/ | — | reviewed (stage C, Opus) from evidence |  |
| orbit-play-ps5 | orbit-play-ps5 | 34179/tcp | http | http://{host}:34179/ | process | reviewed (stage C, Opus) from evidence |  |
| orbit-store | PPSA99177 | 34177/tcp | http | http://{host}:34177/ | — | reviewed (stage C, Opus) from evidence |  |
| orion-media-center | PPSA99062 | 9062/tcp | http | http://{host}:9062/ | title | reviewed (stage C, Opus) from evidence |  |
| pcc-player-cloud-connect | PPSA99777 | 9123/tcp | http | http://{host}:9123/ | title | reviewed (stage C, Opus) from evidence |  |
| prosperotv | PPSA99003 | 8888/tcp | http | http://{host}:8888/ | title | reviewed (stage C, Opus) from evidence |  |
| ps5-center | PPSA99951 | 52372/tcp | http | http://{host}:52372/ | title | reviewed (stage C, Opus) from evidence |  |
| ps5-cleanup | PSCL00001 | 9100/tcp | http | http://{host}:9100/ | title | reviewed (stage C, Opus) from evidence |  |
| ps5-disk-space-analyzer | ps5-disk-space-analyzer | 8833/tcp | http | http://{host}:8833/ | title | reviewed (stage C, Opus) from evidence |  |
| ps5-dump-forge | ps5-dump-forge | 8095/tcp | http | http://{host}:8095/ | title | reviewed (stage C, Opus) from evidence |  |
| ps5-ecam | PPSA99360 | 8080/tcp | http | http://{host}:8080/ | title | reviewed (stage C, Opus) from evidence |  |
| ps5-hen |  | 9002/tcp | tcp |  | — | RECOG4 stage C: hen/include/config.h:22 RPC |  |
| ps5-pc-game-launcher | PPSA99587 | 9030/tcp | http | http://{host}:9030/ | title | reviewed (stage C, Opus) from evidence |  |
| ps5-signal |  | 9150/tcp | http | http://{host}:9150/ | — | 127.0.0.1:9150 only (README.md:84): not visible on the console address |  |
| ps5-smbd | ps5-smbd | 445/tcp | tcp |  | — | reviewed (stage C, Opus) from evidence |  |
| ps5-webkit-autoloader-x |  | 18282/tcp | http | http://{host}:18282/ | title | RECOG4 stage C: FORK.md:59, loopback |  |
| ps5buddy | PPSA83602 | 8443/tcp | http | http://{host}:8443/ | title | HTTPS |  |
| r-gie5 | PPSA99520 | 8085/tcp | http | http://{host}:8085/ | — | reviewed (stage C, Opus) from evidence |  |
| seeker | PPSA99477 | 2242/tcp | tcp |  | — | reviewed (stage C, Opus) from evidence |  |
| signal-companion | PPSA69426 | 9150/tcp | tcp |  | — | reviewed (stage C, Opus) from evidence |  |
| solanum | PPSA76526 | 8788/tcp | http | http://{host}:8788/ | — | reviewed (stage C, Opus) from evidence |  |
| switch-store |  | 34279/tcp | http | http://{host}:34279/ | — | native/service/svc.h:8, used through 127.0.0.1 |  |
| tokenstation5 | PPSA99555 | 8081/tcp | http | http://{host}:8081/ | — | reviewed (stage C, Opus) from evidence |  |
| trinityxsx | PPSA83601 | 8361/tcp | http | http://{host}:8361/ | title | reviewed (stage C, Opus) from evidence |  |
| vitrine | PPSA99850 | 8730/tcp | http | http://{host}:8730/ | — | reviewed (stage C, Opus) from evidence |  |
| welcomehubactivator | welcomehubactivator | 7777/tcp | http | http://{host}:7777/ | process | RECOG4 stage C: dev/config.h:29 |  |
| wheelpad | PPSA91290 | 47329/tcp | tcp |  | — | reviewed (stage C, Opus) from evidence |  |
| youtube-max-d | PPSA99991 | 8765/tcp | http | http://{host}:8765/ | title | reviewed (stage C, Opus) from evidence |  |

## Medium (нужна проверка): 60

| id | titleid / pm_id | порты | тип | URL | опознание | почему | OK? |
| --- | --- | --- | --- | --- | --- | --- | --- |
| actremotelink |  | 31337/tcp | tcp |  | — | reviewed (RECOG4) from evidence |  |
| alembic | PPSA99594 | 5940/tcp | http | http://{host}:5940/ | title | reviewed (stage C, Opus) from evidence |  |
| art-swap | PPSA99318 | 9118/tcp, 9117/tcp | http | http://{host}:9118/ | title | reviewed (stage C, Opus) from evidence |  |
| chiral-ftp | PPSA96024 | 2121/tcp, 2222/tcp | ftp | ftp://{host}:2121/ | title | reviewed (stage C, Opus) from evidence |  |
| cloud-play | PPSA99600 | 9055/tcp | http | http://{host}:9055/ | title | reviewed (stage C, Opus) from evidence |  |
| davinci-core |  | 8097/tcp | http | http://{host}:8097/ | process | README.md:28 port 8097, the same as Kraken Mount |  |
| ftpsrv-drakmor | ftpsrv-drakmor | 2121/tcp | ftp | ftp://{host}:2121/ | banner | reviewed (stage C, Opus) from evidence |  |
| fuckdlpsteam | PPSA98520 | 8095/tcp | http | http://{host}:8095/ | — | reviewed (stage C, Opus) from evidence |  |
| ghost-play | PPSA99461 | 8090/tcp | http | http://{host}:8090/ | title | reviewed (stage C, Opus) from evidence |  |
| ghost-stream | PPSA99460 | 9962/tcp, 9963/tcp | http | http://{host}:9962/ | — | reviewed (stage C, Opus) from evidence |  |
| gtavi-ps5-qol-payloads |  | 47999/tcp | http | http://{host}:47999/ | — | RECOG4 stage C: README.md:41 |  |
| gyroaim | PPSA99510 | 6080/tcp | http | http://{host}:6080/ | title | reviewed (stage C, Opus) from evidence |  |
| liveshell | liveshell | 9050/tcp | http | http://{host}:9050/ | title | src/liveshell.hpp:10 kWebPort 9050, liveshell_page.html:4 title. Port 9049 is the STOP port (liveshell.hpp:11, liveshell_daemon.cpp stop_thread): a bare connection stops LiveShell, ps5-dash never connects to it |  |
| machetesavegamemanager | PPSA99700 | 8383/tcp | http | http://{host}:8383/ | title | reviewed (stage C, Opus) from evidence |  |
| nanodns | nanodns | 53/udp | udp |  | quiet | reviewed (stage C, Opus) from evidence |  |
| neoenabler | neoenabler | 8765/tcp | http | http://{host}:8765/ | title | reviewed (stage C, Opus) from evidence |  |
| nexhen |  | 8000/tcp | http | http://{host}:8000/ | title | RECOG4 stage C: globals.h:64 RPC_SERVER_PORT |  |
| nuvio-max-d | PPSA99288 | 8088/tcp | http | http://{host}:8088/ | title | reviewed (stage C, Opus) from evidence |  |
| nuvio-pro | PPSA99996 | 4173/tcp | http | http://{host}:4173/ | title | reviewed (stage C, Opus) from evidence |  |
| nuvio-ps5 | PPSA99997 | 4173/tcp | http | http://{host}:4173/ | — | reviewed (stage C, Opus) from evidence |  |
| onionhen | onionhen | 12800/tcp, 1337/tcp, 9090/tcp, 9081/tcp | http | http://{host}:12800/ | process | etaHEN fork, ports inherited |  |
| openrct2-native-port | PPSA99728 | 9666/tcp | http | http://{host}:9666/ | title | reviewed (stage C, Opus) from evidence |  |
| photo-splat-vr | PPSA99770 | 8090/tcp | http | http://{host}:8090/ | title | reviewed (stage C, Opus) from evidence |  |
| pkg-manager | pkg-manager | 8844/tcp | http | http://{host}:8844/ | process | reviewed (stage C, Opus) from evidence |  |
| prospero-hi-fi | PPSA99287 | 8182/tcp | http | http://{host}:8182/ | title | reviewed (stage C, Opus) from evidence |  |
| prosperoai | PPSA99004 | 11434/tcp | http | http://{host}:11434/ | title | reviewed (stage C, Opus) from evidence |  |
| prosperosunshine | PPSA47989 | 47990/tcp | http | http://{host}:47990/ | title | Sunshine web UI is HTTPS |  |
| ps5_devloop |  | 9112/tcp | tcp |  | — | payload/main.c:90; 3232 is klogsrv |  |
| ps5_devtools |  | 9113/tcp | http | http://{host}:9113/ | title | reviewed (RECOG4) from evidence |  |
| ps5-airplay |  | 7000/tcp | tcp |  | — | RECOG4 stage C: AirPlay receiver (RTSP); 18186 is the loopback app page |  |
| ps5-app-dumper | ps5-app-dumper | 8081/tcp | http | http://{host}:8081/ | title | reviewed (stage C, Opus) from evidence |  |
| ps5-backup-center | PPSA99950 | 52370/tcp | http | http://{host}:52370/ | title | reviewed (stage C, Opus) from evidence |  |
| ps5-ftp-server |  | 2121/tcp | ftp | ftp://{host}:2121/ | banner | reviewed (RECOG4) from evidence |  |
| ps5-homeassistant | ps5-homeassistant | 9160/tcp | http | http://{host}:9160/ | — | reviewed (stage C, Opus) from evidence |  |
| ps5-localsend |  | 53317/tcp | http | http://{host}:53317/ | title | reviewed (RECOG4) from evidence |  |
| ps5-mod-env |  | 9500/tcp | http | http://{host}:9500/ | title | RECOG4 stage C: README: HTTP 9500, TCP stream 9501 |  |
| ps5-volume-bridge | PPSA91085 | 8085/tcp | http | http://{host}:8085/ | title | reviewed (stage C, Opus) from evidence |  |
| ps5console |  | 7777/tcp | http | http://{host}:7777/ | — | RECOG4 stage C: README.md:32 |  |
| ps5lm | PPSA99575 | 8081/tcp, 8090/tcp | http | http://{host}:8081/ | title | reviewed (stage C, Opus) from evidence |  |
| ps5nas | PPSA27360 | 8000/tcp | http | http://{host}:8000/ | title | reviewed (stage C, Opus) from evidence |  |
| ps5sd | PPSA99576 | 7860/tcp | http | http://{host}:7860/ | title | reviewed (stage C, Opus) from evidence |  |
| ps5sx2 | PPSA99203 | 8844/tcp | http | http://{host}:8844/ | title | reviewed (stage C, Opus) from evidence |  |
| ps5term | FAKE99260 | 2222/tcp | ssh |  | — | reviewed (stage C, Opus) from evidence |  |
| ps5upload-play | FAKE99261 | 9180/tcp | http | http://{host}:9180/ | title | reviewed (stage C, Opus) from evidence |  |
| ps64 | PPSA06464 | 8080/tcp | http | http://{host}:8080/ | — | reviewed (stage C, Opus) from evidence |  |
| pscapture |  | 5599/tcp | tcp |  | — | payload/main.c:30 video stream |  |
| psswanstation | PPSA99248 | 3311/tcp | http | http://{host}:3311/ | title | reviewed (stage C, Opus) from evidence |  |
| psteroid5 | PPSA77305 | 6161/tcp | http | http://{host}:6161/ | — | reviewed (stage C, Opus) from evidence |  |
| psviethoa-overlay |  | 8386/tcp | http | http://{host}:8386/ | — | RECOG4 stage C: README_EN.md:28 |  |
| psxs5 | PPSA97510 | 8095/tcp | http | http://{host}:8095/ | title | RECOG4 stage C: src/remote.h:10 REMOTE_PORT 8095 (phone remote) |  |
| recompstore | PPSA92000 | 8380/tcp | http | http://{host}:8380/ | title | reviewed (stage C, Opus) from evidence |  |
| retroarch | PPSA99169 | 6769/tcp | http | http://{host}:6769/ | title | reviewed (stage C, Opus) from evidence |  |
| rommps | PPSA76677 | 8780/tcp | http | http://{host}:8780/ | title | reviewed (stage C, Opus) from evidence |  |
| spot5 | PPSA99061 | 7864/tcp | http | http://{host}:7864/ | — | reviewed (stage C, Opus) from evidence |  |
| stremio-plus | PPSA74126 | 9029/tcp | http | http://{host}:9029/log | — | reviewed (stage C, Opus) from evidence |  |
| swanstationps5 | PPSA98510 | 8095/tcp | http | http://{host}:8095/ | title | RECOG4 stage C: src/remote.h:10 REMOTE_PORT 8095 (phone remote) |  |
| tubeblock | PPSA98260 | 8090/tcp | http | http://{host}:8090/ | title | reviewed (stage C, Opus) from evidence |  |
| webkit-autoloader-installer | webkit-autoloader-installer | 18181/tcp | http | http://{host}:18181/ | title | reviewed (RECOG4) from evidence |  |
| ymirstation | PPSA98642 | 8095/tcp | http | http://{host}:8095/ | title | src/remote.h:10 REMOTE_PORT 8095; TurboStation, MegaStation, CycleStation, RedStation and OdinStation serve the same page with the title "YmirStation settings" (assets/remote.html:6), they cannot be told apart |  |
| ytps5-sponsorblock |  | 4040/tcp | http | http://{host}:4040/ | — | reviewed (RECOG4) from evidence |  |

## High (README + код): 66

Достаточно выборочной проверки.

| id | порты | URL | опознание |
| --- | --- | --- | --- |
| app-title | 39031 | http://{host}:39031/ | title |
| apr-emu-updater | 6971 | http://{host}:6971/ | — |
| betterlan-client | 9031, 9032 |  | — |
| bfpilot | 5905 | http://{host}:5905/ | title |
| breeze | 2878 | http://{host}:2878/ | title |
| cheatrunner | 9999 | http://{host}:9999/ | title |
| cheatspecter | 8744 | http://{host}:8744/ | title |
| disc-dumper | 8045 | http://{host}:8045/ | title |
| doom-native-port | 9666 | http://{host}:9666/ | title |
| elfldr | 9021, 9020 |  | quiet |
| etahen | 12800, 1337, 9090, 9081 | http://{host}:12800/ | title |
| fileden | 9923 | http://{host}:9923/ | title |
| ftpsrv | 2121 | ftp://{host}:2121/ | banner |
| game-library-manager-ps5 | 8095 | http://{host}:8095/ | title |
| game-shop | 8750 | http://{host}:8750/ | title |
| garlic-savemgr | 8082 | http://{host}:8082/ | title |
| gta6-web-menu | 8744 | http://{host}:8744/ | title |
| haul | 8910 | http://{host}:8910/ | title |
| hearbridge | 6767 | http://{host}:6767/ | title |
| hldrive | 8081 | http://{host}:8081/ | title |
| homehider | 8090 | http://{host}:8090/ | title |
| jobeeslair | 34177 | http://{host}:34177/ | title |
| k-inj | 1773 | http://{host}:1773/ | title |
| klogsrv | 3232 |  | quiet |
| legotoypad-virtualtoypadps5-homebrew | 8765 | http://{host}:8765/ | — |
| lpz-framegen | 7979 | http://{host}:7979/ | title |
| maxpack-ps5 | 8095 | http://{host}:8095/ | — |
| miami-ytradio | 9201 | http://{host}:9201/ | title |
| openpsapp | 7777 | http://{host}:7777/ | title |
| pc5 | 8125, 2125 | http://{host}:8125/ | — |
| playkaraoke | 8000 | http://{host}:8000/ | title |
| playpod | 9133 | http://{host}:9133/ | title |
| playtime | 7788 | http://{host}:7788/ | process |
| prefbar | 8998 | http://{host}:8998/ | title |
| ps-patch-system | 23900 | http://{host}:23900/ | — |
| ps4mount | 8770 | http://{host}:8770/ | title |
| ps5-ai-cli | 8035 | http://{host}:8035/ | title |
| ps5-cloud-save | 8082 | http://{host}:8082/ | title |
| ps5-cooling-system-center-pro | 8086 | http://{host}:8086/ | title |
| ps5-download-manager | 8130 | http://{host}:8130/ | title |
| ps5-exporter | 9100 | http://{host}:9100/metrics | header |
| ps5-game-compressor | 5910 | http://{host}:5910/ | title |
| ps5-heatline | 8776 | http://{host}:8776/ | title |
| ps5-litejb | 18182 | http://{host}:18182/ | title |
| ps5-lz4-game-compressor | 5911 | http://{host}:5911/ | title |
| ps5-memcard | 8083 | http://{host}:8083/ | title |
| ps5-nexus-manager | 8085 | http://{host}:8085/ | process |
| ps5-tabshifter | 9095 | http://{host}:9095/ | title |
| ps5-tailscale | 8090 | http://{host}:8090/ | title |
| ps5-wallpaper-modd | 8095 | http://{host}:8095/ | title |
| ps5-web-manager | 8080 | http://{host}:8080/ | title |
| ps5-websrv-payload-menu | 8080 | http://{host}:8080/ | title |
| ps5mg | 7870 | http://{host}:7870/ | title |
| ps5vr | 8090 | http://{host}:8090/ | title |
| pshare | 9078 | http://{host}:9078/ | — |
| pssavecloud | 8082 | http://{host}:8082/ | title |
| ripperps | 8790 | http://{host}:8790/ | title |
| shadowmountplus | 10101 | http://{host}:10101/ | title |
| shsrv | 2323 |  | process |
| sono-ps5 | 8686 | http://{host}:8686/ | title |
| torbox-downloader | 8089 | http://{host}:8089/ | title |
| vlc | 8080 | http://{host}:8080/ | title |
| vox-launcher | 8095 | http://{host}:8095/ | title |
| websrv | 8080 | http://{host}:8080/ | process |
| whateverpad | 8095 | http://{host}:8095/ | title |
| zftpd | 8888, 2120 | http://{host}:8888/ | title |

## Неразобранные неоднозначные записи (этап C): 0

