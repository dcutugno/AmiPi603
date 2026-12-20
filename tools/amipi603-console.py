#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
"""Remote console for AmiPi603 (UDP port 6868).
Usage: amipi603-console.py HOST COMMAND [ARGS]
ping; log [-f]; stall; stall1; shot FILE.png [STEP] [be]; state [COUNT]; bus [COUNT]; pc [COUNT]; board [COUNT]; ppc;
mem HEX_ADDRESS [LENGTH] [FILE]; vmem HEX_ADDRESS [LENGTH] [FILE];
mouse DX DY [BUTTON]; watch HEX_ADDRESS; acc; temp; eth;
v3d [STEP] (9=status, 10=direct off, 11=direct on);
paula-hdmi on|off|state|stats-reset|mode full|silent|observer-only;
hdmi-tone on|off|state|takeover; usb state (read-only controller/port/LUN snapshots).
Paula enable takes a one-time 2 MiB Chip RAM snapshot. Audio features must
be compiled in. The client uses system netcat (nc) for UDP transport;
on macOS this uses the terminal's local network permission."""
import struct, subprocess, sys, time, os, select
if len(sys.argv) < 3 or sys.argv[1] in ('-h', '--help'):
    print(__doc__)
    sys.exit(0 if len(sys.argv) == 2 and sys.argv[1] in ('-h', '--help') else 2)
host, cmd = sys.argv[1], sys.argv[2]
nc = subprocess.Popen(['nc', '-u', host, '6868'], stdin=subprocess.PIPE, stdout=subprocess.PIPE, bufsize=0)
def read(n, timeout):
    data = b''
    while len(data) < n:
        if not select.select([nc.stdout], [], [], timeout)[0]: return None
        chunk = os.read(nc.stdout.fileno(), n - len(data))
        if not chunk: return None
        data += chunk
    return data
def ask(request, tries=5, timeout=1.0):
    """Reply: command, length (two bytes), payload. Return payload or None."""
    for _ in range(tries):
        nc.stdin.write(request)
        head = read(3, timeout)
        if head and head[:1] == request[:1]:
            return read(struct.unpack('>H', head[1:])[0], 1.0) if head[1:] != b'\0\0' else b''
    return None
def print_dma_mapping(d):
    reasons = {0: 'ok', 2: 'channel-busy', 3: 'dma-fault', 4: 'stop-timeout', 5: 'build-disabled',
               101: 'register-map', 102: 'dt-node', 103: 'dt-channel-mask',
               104: 'physical-range-or-alignment', 105: 'noncontiguous', 106: 'dma-bus-range'}
    print(f'dma_channel={d[0]} dma_bits={d[1]} dma_phys=0x{(d[2]<<32)|d[3]:010x} '
          f'dma_dt_mask=0x{d[4]:08x} dma_bus=0x{(d[7]<<32)|d[8]:010x} '
          f'dma_reg_phys=0x{(d[9]<<32)|d[10]:010x}')
    print(f'dma_legacy_reason={d[5]}:{reasons.get(d[5], "unknown")} dma_legacy_mask=0x{d[6]:08x}')
try:
    if cmd == 'usb':
        if sys.argv[3:] != ['state']:
            sys.exit('usb: state')
        reasons = {0:'ok', 9:'snapshot-busy', 255:'build-disabled', 700:'waiting-for-board', 701:'worker-unavailable'}
        results = ('ok','absent','range','io','timeout','stall','protocol','sense','unsupported','busy')
        stages = {1:'dt',2:'arena-map',3:'pcie',4:'xhci',5:'enumeration',6:'lun-read'}
        def usb_page(page):
            reply = ask(b'U'+bytes([page]))
            if reply is None or len(reply)!=512:
                sys.exit('usb: no valid snapshot; firmware must support U')
            v = struct.unpack('>128I', reply)
            if v[0]!=1:
                sys.exit('usb: unsupported snapshot version')
            return v
        v = usb_page(0)
        reason = reasons.get(v[1], stages.get(v[1]//100,'unknown')+'-'+
                             (results[v[1]%100] if v[1]%100<len(results) else 'unknown'))
        states = ('off','reset','link','firmware','ready','failed')
        print(f'usb phase={v[2]} reason={v[1]}:{reason} worker=1 read_only={v[29] if v[28] else 1}' + (f' guest_units={v[30]}' if v[28] else ''))
        print(f'pcie={states[v[3]] if v[3]<len(states) else "unknown"} link=0x{v[4]:08x} '
              f'xhci=0x{v[5]:04x} ports={v[6]}')
        print(f'commands={v[7]} transfers={v[8]} errors={v[9]} stalls={v[10]} '
              f'BOT_resets={v[11]} timeouts={v[12]} port_changes={v[13]}')
        print(f'controller_resets={v[26]} sense_errors={v[27]} sd_checks={v[15]} sd_max_gap_us={v[16]}')
        print(f'DMA physical=0x{(v[17]<<32)|v[18]:x} bus=0x{(v[19]<<32)|v[20]:x} bytes={v[21]} '
              f'inbound_bus=0x{(v[22]<<32)|v[23]:x} inbound_bytes={(v[24]<<32)|v[25]}')
        for port in range(1,min(v[14],16)+1):
            w=usb_page(port)
            if port>v[6] and not w[12]: continue
            if w[1]==9:
                print(f'port={port} snapshot-busy'); continue
            print(f'port={port} connected={w[4]} speed={w[5]} VID:PID={w[6]:04x}:{w[7]:04x} '
                  f'class=0x{w[8]:02x} configured={w[9]} generation={w[11]} root_port={w[12]} hub_port={w[13]}')
            if w[126]==1:
                enum_states=('off','pending','ready','backoff','failed')
                enum_steps=('none','root-debounce','root-reset','root-reset-recovery','enable-slot',
                    'address-device','get-device-8','evaluate-ep0','get-device-18','get-config-9',
                    'get-config-full','hub-validate','set-configuration','get-hub-descriptor',
                    'configure-hub-slot','port-power','power-good-wait','get-port-status',
                    'clear-port-change','child-reset','child-reset-wait','child-reset-recovery',
                    'configure-bulk','get-max-lun','child-debounce')
                name=enum_steps[w[114]] if w[114]<len(enum_steps) else 'unknown'
                state=enum_states[w[112]] if w[112]<len(enum_states) else 'unknown'
                print(f'  enumeration={state} attempts={w[113]}/3 retry_ms={w[119]} '
                      f'last_step={name} detail=0x{w[115]:08x} result={w[118]} cc={w[116]} cmd={w[117]} '
                      f'failures={w[120]} attachment={w[121]}')
                if w[122]:
                    print(f'  hub_ports={w[122]} ttt={w[123]} mtt={w[124]} '
                          f'power_good_ms={w[125]} status=control-poll')
            if not w[9]: continue
            for lun in range(min(w[10],16)):
                a=16+6*lun; blocks=(w[a+1]<<32)|w[a+2]
                print(f'  lun={lun} present={w[a]} blocks={blocks} block_bytes={w[a+3]} '
                      f'capacity_bytes={blocks*w[a+3]} change={w[a+4]} sense=0x{w[a+5]:06x}')
        sys.exit(0)
    elif cmd == 'paula-hdmi':
        if len(sys.argv)==5 and sys.argv[3]=='mode' and sys.argv[4] in ('full','silent','observer-only'):
            action={'full':3,'silent':4,'observer-only':5}[sys.argv[4]]
        elif len(sys.argv)==4 and sys.argv[3] in ('off','on','state','stats-reset'):
            action={'off':0,'on':1,'state':2,'stats-reset':6}[sys.argv[3]]
        else:
            sys.exit('paula-hdmi: on|off|state|stats-reset|mode full|silent|observer-only (off before mode)')
        reply = ask(b'J' + bytes([action]), tries=1, timeout=2.0)
        phases = ('off', 'snapshot', 'running', 'stopping', 'fault-muted', 'waiting-hdmi')
        reasons = {0: 'ok', 1: 'requires-core-2', 2: 'bad-command', 3: 'requires-real-pistorm32',
                   4: 'event-overflow-off-on-required', 5: 'late-event-or-render-budget',
                   6: 'hdmi-stopped-enable-again', 7: 'reset', 8: 'busy-use-off-first',
                   9: 'unsupported-timer-frequency', 10: 'hdmi-error', 11: 'bus-not-ready', 12: 'bus-access-failed', 255: 'disabled-build-with-PPC_PAULA_HDMI=ON'}
        if reply is None:
            sys.exit('paula-hdmi: no reply; mutation not retried; use paula-hdmi state')
        if len(reply) not in (288, 296, 316, 360, 364, 384, 552):
            sys.exit('paula-hdmi: unknown response; firmware must support J')
        v = struct.unpack('>' + str(len(reply)//4) + 'I', reply)
        if (v[0], len(v)) not in ((1, 72), (2, 74), (3, 79), (4, 90), (5, 91), (6, 96), (7, 138)) or v[2] >= len(phases):
            sys.exit('paula-hdmi: unknown state version/phase')
        reason = reasons.get(v[1], f'hdmi-start-error-{v[1]-100}' if 100 <= v[1] < 200 else 'unknown')
        print(f'enabled={v[3]} phase={phases[v[2]]} sample_rate={v[4]} paula_clock={v[5]} result={v[1]}:{reason}')
        print(f'events={v[6]} consumed={v[7]} ring_overflows={v[8]} shadow_misses={v[9]} '
              f'pcm_shortages={v[10]} fifo_underruns={v[11]} audio_errors=0x{v[12]:08x} queued={v[21]}')
        print(f'snapshot_bytes={v[13]} snapshot_reads={v[14]} snapshot_us={(v[15]<<32)|v[16]} '
              f'resyncs={v[17]} modulation_writes={v[18]} period_clamps={v[19]} late_events={v[20]} '
              f'generation={v[22]} frames={(v[24]<<32)|v[25]}')
        print(f'external_dma_invisible={v[23]} external_dma_writes=unknown '
              f'DMACON=0x{v[26]:04x} model_INTREQ=0x{v[27]:04x}')
        if v[0] >= 2:
            print(f'led_filter={v[72]} filter_clips={v[73]}')
        else:
            print('led_filter=unavailable (firmware protocol v1)')
        if v[0] >= 3:
            print(f'dma={v[74]} ring_lead_ms={v[75]/1000:.3f} ring_min_ms={v[76]/1000:.3f} recoveries={v[77]} dma_reason={v[78]}')
        if v[0] >= 4:
            print_dma_mapping(v[79:90])
        if v[0] >= 5:
            print(f'auto_restarts={v[90]}')
        if v[0] >= 6:
            bus_reasons = ('ok', 'not-ready', 'lock-timeout', 'transaction-timeout', 'batch-timeout')
            print(f'bus_ready={v[91]} guest_rtg_ready={v[95]} bus_result={v[92]}:'
                  f'{bus_reasons[v[92]] if v[92]<len(bus_reasons) else "unknown"} '
                  f'bus_timeouts={v[93]} bus_last=0x{v[94]:06x}')
        if v[0]>=7:
            names=('full','silent','observer-only')
            q=lambda i: (v[i]<<32)|v[i+1]
            print(f'mode={names[v[96]] if v[96]<3 else "unknown"} renderer_core={v[97]} '
                  f'observer_calls={q(98)} observer_samples={q(100)} observer_cycles={q(102)} '
                  f'observer_max_cycles={q(104)} observer_dropped={q(106)} sample_every={v[108]} observer_pmcr=0x{v[109]:08x}')
            print(f'observer_mean_cycles={q(102)/q(100) if q(100) else 0:.2f} '
                  f'observer_est_cycles={int(q(98)*q(102)/q(100)) if q(100) else 0} (sample estimate; includes timer overhead)')
            keys=('other_including_idle_us','v3d_us','paula_us','yield_us','hdmi_us','idle_est_us',
                  'yield_checks','yield_services','yield_delay_us','yield_max_us','yield_last_us',
                  'render_batches','render_frames','elapsed_us')
            print('core2 '+' '.join(f'{key}={q(110+2*i)}' for i,key in enumerate(keys)))
        for ch in range(4):
            c = v[28+ch*11:39+ch*11]
            print(f'ch{ch}: state={c[0]} dma={c[1]} LC=0x{c[2]:06x} ptr=0x{c[3]:06x} '
                  f'LEN={c[4]} remaining={c[5]} PER={c[6]} VOL={c[7]} words={c[8]} '
                  f'resyncs={c[9]} setup_mask=0x{c[10]:02x}')
        if v[2] == 1:
            print('Snapshot in progress; poll paula-hdmi state, then start the player.')
        sys.exit(0 if v[1] == 0 else 1)
    if cmd == 'hdmi-tone':
        if len(sys.argv) != 4 or sys.argv[3] not in ('on', 'off', 'state', 'takeover'):
            sys.exit('hdmi-tone: on|off|state|takeover')
        action = {'off': 0, 'on': 1, 'state': 2, 'takeover': 3}[sys.argv[3]]
        # Mutations are sent once; a lost reply must not silently restart a test.
        reply = ask(b'O' + bytes([action]), tries=1, timeout=2.0)
        phases = ('off', 'starting-stop', 'starting-packet', 'running', 'stopping', 'waiting-mode-link', 'waiting-pcm')
        reasons = {0: 'ok', 1: 'requires-core-2', 2: 'bad-command', 3: 'not-bcm2711-or-map',
                   4: 'unsupported-clock-readback', 5: 'no-hdmi-link-or-packets',
                   6: 'audio-already-owned', 7: 'audio-stop-or-packet-timeout', 8: 'mode-busy',
                   9: 'mode-changed-enable-again', 10: 'link-lost-enable-again',
                   11: 'dma-unavailable-or-stop-failed', 12: 'hdmi-or-dma-error',
                   255: 'disabled-build-with-PPC_HDMI_AUDIO=ON'}
        for attempt in range(25):
            if reply is None:
                sys.exit('hdmi-tone: no response (not retried); check hdmi-tone state')
            if len(reply) not in (96, 300, 320, 364, 368):
                sys.exit('hdmi-tone: unknown response; does this firmware support O?')
            v = struct.unpack('>' + str(len(reply) // 4) + 'I', reply)
            if (v[0], len(v)) not in ((1, 24), (2, 75), (3, 80), (4, 91), (5, 92)) or v[2] >= len(phases):
                sys.exit('hdmi-tone: nieznana wersja/stan fazy')
            if action == 2 or v[1] or v[2] in (0, 3, 5, 6):
                break
            time.sleep(0.01)
            reply = ask(b'O\x02', tries=1, timeout=2.0)
        else:
            sys.exit('hdmi-tone: operation still in progress; check hdmi-tone state')
        print(f'enabled={v[3]} phase={phases[v[2]]} sample_rate={v[4]} pixel_clock={v[5]} '
              f'N={v[6]} CTS={v[7]} samples_fed={(v[8] << 32) | v[9]} '
              f'fifo_underruns={(v[10] << 32) | v[11]} audio_errors=0x{v[12]:08x}')
        print(f'last_service_MAI_CTL=0x{v[13]:08x} last_service_packet_status=0x{v[14]:08x} '
              f'ring_shortages={(v[15] << 32) | v[16]} clock_source={"RM/PHY" if v[17] else "none"} '
              f'result={v[1]}:{reasons.get(v[1], "unknown")}')
        print('clock_raw: ' + ' '.join(f'{name}=0x{value:08x}' for name, value in
              zip(('rm_offset', 'vco_div', 'rm_format', 'pll_ctl0', 'pll_ctl1', 'pdiv'), v[18:24])))
        if v[0] >= 3:
            print(f'dma={v[75]} ring_lead_ms={v[76]/1000:.3f} ring_min_ms={v[77]/1000:.3f} recoveries={v[78]} dma_reason={v[79]}')
        if v[0] >= 4:
            print_dma_mapping(v[80:91])
        if v[0] >= 5:
            print(f'auto_restarts={v[91]}')
        if v[0] >= 2:
            raw_names = ('HA_CTL(MAI_CTL)', 'HA_RAM_CFG', 'HA_RAM_STATUS', 'AUDIO_PACKET_CONFIG',
                         'ACR_CRP', 'CTS0', 'CTS1', 'MAI_FMT', 'MAI_SMP', 'MAI_THR',
                         'MAI_CHANNEL_MAP', 'MAI_CONFIG', 'PHY_POWER')
            def print_raw(label, raw):
                for first in (0, 4, 7, 10):
                    end = {0: 4, 4: 7, 7: 10, 10: 13}[first]
                    print(label + ': ' + ' '.join(f'{raw_names[i]}=0x{raw[i]:08x}' for i in range(first, end)))
                print(label + '_infoframe: ' + ' '.join(f'{value:08x}' for value in raw[13:22]))
            raw_status = {0: 'not-sampled', 1: 'valid', 2: 'unsupported-platform-map', 3: 'mode-busy'}
            print(f'live_readback={raw_status.get(v[24], "unknown")} live_pixel_clock={v[73]}')
            if v[24] == 1:
                raw = v[25:47]
                print_raw('live', raw)
                n, cts0, cts1 = raw[4] & 0xfffff, raw[5] & 0xfffff, raw[6] & 0xfffff
                # This is register arithmetic, not proof of packets or audible PCM.
                rate = f'{v[73] * n / (128 * cts0):.6f}' if v[73] and n and cts0 and raw[4] & (1 << 24) else 'unavailable'
                print(f'live_acr: N={n} CTS0={cts0} CTS1={cts1} rate_from_cts0={rate} '
                      f'mai_enabled={int(bool(raw[0] & 8))} audio_infoframe_enabled={int(bool(raw[1] & 16))}')
            restore = ('none', 'inactive-settings-restored', 'audio-disabled-no-producer',
                       'deferred-stop-timeout', 'discarded-mode-change')
            print(f'snapshot_present={v[69]} snapshot_valid={v[70]} takeover={v[71]} '
                  f'owned={v[74]} restore={restore[v[72]] if v[72] < len(restore) else "unknown"}')
            if v[69]:
                print_raw('saved', v[47:69])
        else:
            print('live_readback=unavailable: firmware protocol v1; rebuild for raw state/takeover')
        sys.exit(0 if v[1] == 0 else 1)
    if cmd == 'v3d':
        try:
            step = int(sys.argv[3]) if len(sys.argv) > 3 else 0
        except ValueError:
            sys.exit('v3d: step must be a number from 0 to 11')
        if step not in range(12):
            sys.exit('v3d: step must be a number from 0 to 11')
        before = ask(b'L' + struct.pack('>I', 0))
        if before is None or len(before) < 8:
            sys.exit('v3d: cannot read log position')
        offset = struct.unpack('>I', before[:4])[0]
        # Never retry G: a lost UDP reply does not authorize another reset or submission.
        result = ask(b'G' + bytes([step]), tries=1, timeout=300.0 if step in (0, 8) else 30.0)
        for _ in range(128):
            reply = ask(b'L' + struct.pack('>I', offset))
            if reply is None or len(reply) < 8:
                sys.exit('v3d: no log response; check log after restart')
            total, start = struct.unpack('>II', reply[:8])
            if start != offset:
                print('[client] some new log data was overwritten')
            data = reply[8:]
            sys.stdout.write(data.decode('latin-1')); sys.stdout.flush()
            offset = start + len(data)
            if offset >= total:
                break
        else:
            sys.exit('v3d: log still growing; continue with log')
        if result is None:
            sys.exit('v3d: no G acknowledgement (not retried); check the log for the result')
        if result not in (b'\x00', b'\x01', b'\x02', b'\xff'):
            sys.exit('v3d: unknown response; does this firmware support G?')
        sys.exit(0 if result == b'\x00' else 1)
    if cmd == 'temp':
        # Pi temperature (1/1000 C) and throttling flags from the firmware; ask by hand, not in a loop
        r = ask(b'T')
        if r is None or len(r) < 8: sys.exit('no response')
        t, f = struct.unpack('>II', r[:8])
        names = {0: 'under-voltage', 1: 'freq-capped', 2: 'throttled', 3: 'soft-temp-limit',
                 16: 'under-voltage-seen', 17: 'freq-capped-seen', 18: 'throttled-seen', 19: 'soft-temp-limit-seen'}
        print(f'temp={t/1000:.1f}C throttled=0x{f:05x} ' + ' '.join(n for b, n in names.items() if f >> b & 1))
        sys.exit(0)
    if cmd == 'ping':
        r = ask(b'P')
        print('no response' if r is None else r.split(b'\0')[0].decode() + (', cable used by guest' if r[-1] else ''))
        sys.exit(r is None)
    if cmd == 'state':
        # Sample every half second to check CPU and bus activity.
        for _ in range(int(sys.argv[3]) if len(sys.argv) > 3 else 6):
            r = ask(b'S')
            if r is None: sys.exit('no response')
            pc, sr, count, last = struct.unpack('>IIII', r[:16])
            print(f'68k PC={pc:08x} SR={sr:04x}  bus: {count} accesses, last at {last:08x}')
            time.sleep(0.5)
        sys.exit(0)
    if cmd == 'bus':
        # Bus address histogram from multiple samples: CPU access targets.
        from collections import Counter
        c = Counter(); n = int(sys.argv[3]) if len(sys.argv) > 3 else 200
        for _ in range(n):
            r = ask(b'S')
            if r is None: sys.exit('no response')
            c.update(struct.unpack('>16I', r[16:80]))
        for a, k in c.most_common(24): print(f'{a:08x} {k}')
        sys.exit(0)
    if cmd == 'vmem':
        # PPC guest memory by effective address: vmem HEX_ADDRESS [LENGTH] [FILE]
        at = int(sys.argv[3], 16) & ~3; total = (int(sys.argv[4], 0) if len(sys.argv) > 4 else 64) + 3 & ~3; out = b''
        while len(out) < total:
            r = ask(b'V' + struct.pack('>IH', at + len(out), min(512, total - len(out))))
            if not r: sys.exit('no response')
            out += r
        if len(sys.argv) > 5: open(sys.argv[5], 'wb').write(out)
        else:
            for i in range(0, len(out), 16):
                row = out[i:i + 16]
                print(f'{at + i:08x}  {row.hex(" ")}  {"".join(chr(c) if 32 <= c < 127 else "." for c in row)}')
        sys.exit(0)
    if cmd == 'watch':
        # PPC guest memory write watch: watch HEX_ADDRESS (0 disables); reports appear as [WATCH]
        if ask(b'W' + struct.pack('>I', int(sys.argv[3], 16))) is None: sys.exit('no response')
        sys.exit(0)
    if cmd == 'shot':
        # Screenshot from the guest's video memory, without the guest: shot FILE.png [STEP] [be]
        # STEP: every STEP-th pixel and row (1 = full size, 0 or none = about 640 pixels wide). 16-bit screens are taken as RGB565 little endian
        # (the Workbench format, RGB16PC) unless "be" is given; 32-bit as B8G8R8A8.
        import zlib
        out = sys.argv[3]; step = int(sys.argv[4]) if len(sys.argv) > 4 else 0; be = 'be' in sys.argv[5:]
        r = ask(b'X' + struct.pack('>HHHB', 0, 0, 0, 1))
        if r is None: sys.exit('no response')
        w, h, depth = struct.unpack('>HHB', r[:5])
        if depth not in (16, 32): sys.exit(f'nothing on the screen ({w}x{h}, {depth} bits)')
        if step == 0: step = max(1, w // 640)          # 0: about 640 pixels wide
        # the console sends at most 1024 bytes: 3 (head) + 5 (screen) + pixels
        bpp = depth // 8; per = 1016 // bpp; cols = (w + step - 1) // step; rows = []
        for y in range(0, h, step):
            line = b''
            while len(line) < cols * bpp:
                x = (len(line) // bpp) * step
                r = ask(b'X' + struct.pack('>HHHB', y, x, min(per, cols - len(line) // bpp), step))
                if not r or len(r) <= 5: sys.exit(f'no pixels at row {y}')
                line += r[5:]
            px = bytearray()
            for i in range(0, len(line), bpp):
                if bpp == 2:
                    v = (line[i] << 8 | line[i + 1]) if be else (line[i] | line[i + 1] << 8)
                    px += bytes(((v >> 8) & 0xf8, (v >> 3) & 0xfc, (v << 3) & 0xf8))
                else:
                    px += bytes((line[i + 2], line[i + 1], line[i]))
            rows.append(b'\0' + bytes(px))
        def chunk(t, d): return struct.pack('>I', len(d)) + t + d + struct.pack('>I', zlib.crc32(t + d))
        png = b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR', struct.pack('>IIBBBBB', cols, len(rows), 8, 2, 0, 0, 0))
        png += chunk(b'IDAT', zlib.compress(b''.join(rows), 6)) + chunk(b'IEND', b'')
        open(out, 'wb').write(png)
        print(f'{out}: {cols}x{len(rows)} of {w}x{h}, {depth} bits')
        sys.exit(0)
    if cmd == 'mem':
        # Amiga memory: mem HEX_ADDRESS [LENGTH] [FILE], hex dump or file output.
        at = int(sys.argv[3], 16); total = int(sys.argv[4], 0) if len(sys.argv) > 4 else 64; out = b''
        while len(out) < total:
            r = ask(b'M' + struct.pack('>IH', at + len(out), min(512, total - len(out))))
            if not r: sys.exit('no response')
            out += r
        if len(sys.argv) > 5: open(sys.argv[5], 'wb').write(out)
        else:
            for i in range(0, len(out), 16):
                row = out[i:i + 16]
                print(f'{at + i:08x}  {row.hex(" ")}  {"".join(chr(c) if 32 <= c < 127 else "." for c in row)}')
        sys.exit(0)
    if cmd == 'pc':
        # 68k PC histogram and stack pointer range from interrupt samples.
        from collections import Counter
        c = Counter(); lo, hi = 0xffffffff, 0
        for _ in range(int(sys.argv[3]) if len(sys.argv) > 3 else 100):
            r = ask(b'I')
            if r is None: sys.exit('no response')
            v = struct.unpack('>32I', r)
            c.update(v[0::2]); lo = min(lo, *v[1::2]); hi = max(hi, *v[1::2])
        for a, k in sorted(c.items()): print(f'{a:08x} {k}')
        print(f'stos {lo:08x}..{hi:08x}')
        sys.exit(0)
    if cmd == 'acc':
        # First 68k accesses outside local memory after the last board reset.
        r = ask(b'A')
        if r is None: sys.exit('no response')
        v = struct.unpack('>128I', r)
        for i in range(64):
            a, x = v[2 * i], v[2 * i + 1]
            if not a and not x: continue
            print(f'{i:2} {a:08x} ' + (f'read {x & 0xffff}' if x >> 16 == 0xeeee else f'write {x:08x}'))
        sys.exit(0)
    if cmd == 'mouse':
        # OS4 mouse: mouse DX DY [1 = left button pressed]; wait for motion delivery.
        dx, dy = int(sys.argv[3]), int(sys.argv[4]); button = int(sys.argv[5]) if len(sys.argv) > 5 else 0
        while dx or dy or button is not None:
            sx, sy = max(-30000, min(30000, dx)), max(-30000, min(30000, dy)); dx -= sx; dy -= sy
            if ask(b'K' + struct.pack('>hhB', sx, sy, button)) is None: sys.exit('no response')
            if not dx and not dy: break
        for _ in range(600):
            r = ask(b'K' + struct.pack('>hhB', 0, 0, button))
            if r is None: sys.exit('no response')
            if struct.unpack('>hh', r) == (0, 0): break
            time.sleep(0.1)
        sys.exit(0)
    if cmd == 'board':
        for _ in range(int(sys.argv[3]) if len(sys.argv) > 3 else 3):
            r = ask(b'B')
            if r is None: sys.exit('no response')
            v = struct.unpack('>12I', r[:48])
            print(f'board: registers {v[0]:08x} {v[1]:08x}  PPC run={v[2]} paused={v[3]} resets={v[4]} ext_irq={v[5]} '
                  f'maprom/halt68k/int2/ipl={v[6]:08x} zdarzenia={v[7]}  PPC PC={v[8]:08x} MSR={v[9]:08x} LR={v[10]:08x} SRR0={v[11]:08x}'
                  + (f'  SD: {struct.unpack(">I", r[48:52])[0]} commands, last sector {struct.unpack(">I", r[52:56])[0]}' if len(r) >= 56 else ''))
            time.sleep(0.5)
        sys.exit(0)
    if cmd == 'ppc':
        sys.exit(ask(b'D') is None)
    if cmd == 'membench':       # PPC_PERF build: ARM memory throughput; results on the console (then: log)
        sys.exit(ask(b'Y') is None)
    if cmd == 'rtgbench':       # PPC_RTG_STAT build: memory speeds of the drawing code; results in the log
        sys.exit(ask(b'g', tries=1, timeout=20.0) is None)
    if cmd == 'stall':          # PPC_WATCHDOG build: stop the housekeeper; the Pi restarts after 15 s
        sys.exit(ask(b'z') is None)
    if cmd == 'stall1':         # PPC_WATCHDOG 6/7 with PPC_NET_CORE1: stop core 1 holding the cable; restart after about 35 s
        sys.exit(ask(b'Z') is None)
    if cmd == 'quit':
        sys.exit(ask(b'Q') is None)
    if cmd == 'log':
        offset = 0
        while True:
            r = ask(b'L' + struct.pack('>I', offset))
            if r is None: sys.exit('no response')
            total, start = struct.unpack('>II', r[:8]); data = r[8:]
            sys.stdout.write(data.decode('latin-1')); sys.stdout.flush()
            offset = start + len(data)
            if offset >= total:
                if '-f' not in sys.argv: break
                time.sleep(0.5)
finally:
    nc.kill()
