#!/usr/bin/env python3
"""Checks that CDI.xml, the compiled-in CDI byte array, and the C layout all agree.

Nothing fails to compile when they drift, and a stale CDI is silent on the bench: JMRI
shows fields that are not where the firmware thinks they are (the Booster's config_mem_t
once sat 2 bytes off its CDI for two phases before anyone noticed). Run this after ANY
change to CDI.xml, openlcb_user_config.c, config_mem_layout.h or config_mem_helper.h:

    py tools/check_cdi.py              (check only)
    py tools/check_cdi.py --fix-array  (first rewrite _cdi_data[] from CDI.xml, then check)

--fix-array is the one-command replacement for LCC_NODE_STANDARD.md 7's "run
cdi_to_c_array.py and paste the rows": it produces the rows by the same rule and splices
them into openlcb_user_config.c. Everything else in the file is left alone.

Exit status is 0 when everything agrees, 1 otherwise. Checks:

  1. _cdi_data[] in openlcb_user_config.c is byte-for-byte what
     LCC_RPiPico_Common/cdi_to_c_array.py would produce from CDI.xml (the same rule,
     re-implemented below so this script has no cross-repo import).
  2. CDI.xml's <identification> mirrors the command station node's .snip fields
     (LCC_NODE_STANDARD.md 7.3).
  3. Every CDI element sits at the address src/config/config_mem_layout.h says: each
     <segment origin> is walked the way a configuration tool does it (elements back to
     back after their offsets, replicated groups expanded) and compared with the CSCFG_*
     constants.
  4. The int min/max/default of the presence timeout, of the four numeric Short Circuit
     Protection settings and of the two numeric Track Meters and DCC Gateway settings match the
     CSCFG_* constants (config_mem_helper.cpp static_asserts
     those against callbacks_presence.h, and the trip current's against the track driver
     hardware selected in BoardSettings.h).
  5. Reset Control: its default and the three values in its map are the CSCFG_RESET_*
     constants the firmware acts on, so a label in the CDI can never offer a value the
     firmware does not know. Same for the Short Circuit Protection action's two choices and
     the Track Meters on/off and the DCC Gateway mode, and the Accessory Map's choices
     (Phase 19b).
  6. Max Active Locomotives' CDI <max> equals USER_DEFINED_TRAIN_NODE_COUNT
     (openlcb_user_config.h): the firmware's own static_assert (config_mem_helper.h)
     already refuses to compile if these drift apart, but a config-only mistake -- editing
     the CDI's <max> without touching the pool size -- would not trip that assert, since
     it is the pool size the CDI is supposed to describe, not the other way around.
"""
import os
import re
import sys
import xml.etree.ElementTree as ET

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..'))


def read(rel):
    with open(os.path.join(ROOT, rel), encoding='utf-8') as f:
        return f.read()


failures = []


def check(ok, what):
    print(('OK    ' if ok else 'FAIL  ') + what)
    if not ok:
        failures.append(what)


# ---- 1. _cdi_data[] vs CDI.xml -------------------------------------------------------------
# Mirrors cdi_to_c_array.py: each non-blank line, stripped, printable ASCII only, then one 0x00.
xml_text = read('CDI.xml').strip()
expected = []
rows = []
for line in xml_text.splitlines():
    if line.strip() == '':
        continue
    trimmed = line.strip()
    printable = [ord(c) for c in trimmed if 32 <= ord(c) <= 126]
    expected.extend(printable)
    rows.append(''.join(f'0x{b:02X}, ' for b in printable) + f'  // {trimmed}')
expected.append(0)
rows.append('0x00, ' + '  // String terminating null')

user_config = read('openlcb_user_config.c')

if '--fix-array' in sys.argv:
    framing = re.search(r'(_cdi_data\[\]\s*=\s*\{\n\n)(.*?)(\n\};)', user_config, re.S)
    if not framing:
        raise SystemExit('cannot find "_cdi_data[] = {" ... "};" in openlcb_user_config.c')
    rewritten = user_config[:framing.start(2)] + '\n'.join(rows) + user_config[framing.end(2):]
    if rewritten != user_config:
        with open(os.path.join(ROOT, 'openlcb_user_config.c'), 'w', encoding='utf-8', newline='') as f:
            f.write(rewritten)
        user_config = rewritten
        print(f'REWROTE _cdi_data[] in openlcb_user_config.c ({len(expected)} bytes)')
    else:
        print('_cdi_data[] was already up to date')
m = re.search(r'_cdi_data\[\]\s*=\s*\{(.*?)\n\};', user_config, re.S)
if not m:
    check(False, '_cdi_data[] found in openlcb_user_config.c')
    actual = []
else:
    body = '\n'.join(line.split('//')[0] for line in m.group(1).splitlines())   # drop the row comments
    actual = [int(x, 16) for x in re.findall(r'0x([0-9A-Fa-f]{2})', body)]

check(actual == expected, f'_cdi_data[] matches CDI.xml ({len(actual)} bytes in the array, {len(expected)} expected)')
if actual != expected:
    for i, (a, e) in enumerate(zip(actual, expected)):
        if a != e:
            print(f'      first difference at byte {i}: array 0x{a:02X}, CDI.xml 0x{e:02X}')
            break
    print('      regenerate: py tools/check_cdi.py --fix-array')

# ---- 2. <identification> vs .snip ----------------------------------------------------------
cdi = ET.parse(os.path.join(ROOT, 'CDI.xml')).getroot()
ident = {e.tag: e.text for e in cdi.find('identification')}

cs_params = user_config[user_config.index('OpenLcbUserConfig_node_parameters = {'):user_config.index('OpenLcbUserConfig_train_node_parameters = {')]
rev = re.search(r'LCC_NODE_STANDARD_REVISION_STR\s+"(\d+)"', read('StandardVersion.h')).group(1)
# The SNIP fields come from src/firmware_identity.h (Phase 17d: every firmware image carries them
# in its identity marker too); the SNIP block must still name those macros.
identity = read('src/firmware_identity.h')
check(re.search(r'\.snip\.name\s*=\s*CS_SNIP_MANUFACTURER\b', cs_params) is not None, '.snip.name is CS_SNIP_MANUFACTURER')
check(re.search(r'\.snip\.model\s*=\s*CS_SNIP_MODEL\b', cs_params) is not None, '.snip.model is CS_SNIP_MODEL')
check(re.search(r'\.snip\.software_version\s*=\s*CS_SOFTWARE_VERSION_STR\b', cs_params) is not None, '.snip.software_version is CS_SOFTWARE_VERSION_STR')
patch = re.search(r'#define\s+CS_SOFTWARE_PATCH\s+"(\d+)"', identity).group(1)
# BOARD_HARDWARE_VERSION_STR follows the board selected in BoardSettings.h (2026-11-22): one string per
# `#if/#elif defined(CS_BOARD_*)` branch, taken if that board's own `#define` is not commented out, and
# the `#else` one (the v3.0 Node board) otherwise.
board_settings = read('BoardSettings.h')
hw_branches = re.findall(r'#(?:if|elif)\s+defined\((\w+)\)\s*\n\s*#define\s+BOARD_HARDWARE_VERSION_STR\s+"([^"]+)"', board_settings)
hw = re.search(r'#else\s*\n\s*#define\s+BOARD_HARDWARE_VERSION_STR\s+"([^"]+)"', board_settings).group(1)
for board, board_hw in hw_branches:
    if re.search(r'^\s*#define\s+' + board + r'\b', board_settings, re.M):
        hw = board_hw
        break
snip = {
    'manufacturer': re.search(r'#define\s+CS_SNIP_MANUFACTURER\s+"([^"]*)"', identity).group(1),
    'model': re.search(r'#define\s+CS_SNIP_MODEL\s+"([^"]*)"', identity).group(1),
    'hardwareVersion': hw,
    'softwareVersion': f'{rev}.{patch}',
}
for tag, want in snip.items():
    check(ident.get(tag) == want, f'<{tag}> is {ident.get(tag)!r}, .snip says {want!r}')

# ---- 3. element addresses vs config_mem_layout.h -------------------------------------------
layout = read('src/config/config_mem_layout.h')
openlcb_user_config = read('openlcb_user_config.h')


def const_from(text, name):
    m = re.search(r'#define\s+' + name + r'\s+(\d+)', text)
    if m:
        return int(m.group(1))
    # A define naming another one (CSCFG_TRAFFIC_DEFAULT -> CSCFG_TRAFFIC_HIDE).
    return const_from(text, re.search(r'#define\s+' + name + r'\s+([A-Za-z_]\w*)\s*$', text, re.M).group(1))


def const(name):
    return const_from(layout, name)


found = {}   # path -> (address, size)


def walk(elem, addr, path):
    for child in elem:
        tag = child.tag
        if tag in ('name', 'description', 'repname', 'min', 'max', 'default', 'map', 'relation'):
            continue
        name_el = child.find('name')
        name = name_el.text if name_el is not None else tag
        # CDI addressing: an element's offset skips bytes before it; a replicated group's, once
        # before its first copy (as JMRI and web/index.html read it).
        addr += int(child.get('offset', '0'))
        if tag in ('int', 'string'):
            size = int(child.get('size'))
            found[path + '/' + name] = (addr, size)
            addr += size
        elif tag == 'eventid':
            found[path + '/' + name] = (addr, 8)
            addr += 8
        elif tag == 'group':
            reps = int(child.get('replication', '1'))
            for r in range(reps):
                addr = walk(child, addr, path + '/' + name + (f'[{r}]' if reps > 1 else ''))
        else:
            raise SystemExit(f'check_cdi.py does not know the CDI element <{tag}>')
    return addr


segment_origin = {}
for seg in cdi.findall('segment'):
    seg_name = seg.find('name').text
    segment_origin[seg_name] = int(seg.get('origin'))
    check(seg.get('space') == '253', f'segment {seg_name!r} is in space 253')
    walk(seg, int(seg.get('origin')), seg_name)

want = [
    ('Node/Node ID/Node Name', const('CSCFG_ADDR_NODE'), const('CSCFG_LEN_NODE_NAME')),
    ('Node/Node ID/Node Description', const('CSCFG_ADDR_NODE') + const('CSCFG_LEN_NODE_NAME'), const('CSCFG_LEN_NODE_DESCRIPTION')),
    ('Reset Control/Flag', const('CSCFG_ADDR_RESET_CONTROL'), const('CSCFG_LEN_RESET_CONTROL')),
    ('Command Station/Behavior After Power Returns', const('CSCFG_ADDR_OPTIONS'), 1),
    ('Command Station/RailCom Presence Timeout (ms)', const('CSCFG_ADDR_OPTIONS') + 1, 2),
    ('Command Station/Max Active Locomotives', const('CSCFG_ADDR_OPTIONS') + 3, 1),
    ('Track Meters/Reports', const('CSCFG_ADDR_METERS'), 1),
    ('Track Meters/Supply Voltage (0.1 V)', const('CSCFG_ADDR_METERS') + 1, 2),
    ('Track Meters/Report Interval (s)', const('CSCFG_ADDR_METERS') + 3, 1),
    ('DCC Gateway/Mode', const('CSCFG_ADDR_GATEWAY'), 1),
    ('DCC Gateway/Pulse Time (ms)', const('CSCFG_ADDR_GATEWAY') + 1, 2),
    ('DCC Gateway/Queue Time Limit (s)', const('CSCFG_ADDR_GATEWAY') + 3, 1),
    ('Short Circuit Protection/Action After a Trip', const('CSCFG_ADDR_SHORT'), 1),
    ('Short Circuit Protection/Trip Current (mA)', const('CSCFG_ADDR_SHORT') + 1, 2),
    ('Short Circuit Protection/Trip Time (ms)', const('CSCFG_ADDR_SHORT') + 3, 2),
    ('Short Circuit Protection/Retry Count', const('CSCFG_ADDR_SHORT') + 5, 1),
    ('Short Circuit Protection/Retry Delay (s)', const('CSCFG_ADDR_SHORT') + 6, 2),
]
for fn in range(const('CSCFG_THROTTLE_FUNCTIONS')):
    want.append((f'Throttle Screen/F{fn}', const('CSCFG_ADDR_THROTTLE') + fn, 1))
want.append(('LCC Hub/USB Port', const('CSCFG_ADDR_HUB'), 1))
want.append(('WiFi/WiFi', const('CSCFG_ADDR_WIFI'), 1))
want.append(('WiFi/Network Name', const('CSCFG_ADDR_WIFI') + 1, const('CSCFG_LEN_WIFI_SSID')))
want.append(('WiFi/Password', const('CSCFG_ADDR_WIFI') + 1 + const('CSCFG_LEN_WIFI_SSID'), const('CSCFG_LEN_WIFI_PASSWORD')))
meter_sens = const('CSCFG_ADDR_WIFI') + 1 + const('CSCFG_LEN_WIFI_SSID') + const('CSCFG_LEN_WIFI_PASSWORD')
want.append(('Track Meter Sensitivity/Current Sensitivity (mA)', meter_sens, 2))
want.append(('Track Meter Sensitivity/Voltage Sensitivity (0.1 V)', meter_sens + 2, 1))
display = meter_sens + const('CSCFG_LEN_METER_SENS')
want.append(('Display and Console/Clock Format', display, 1))
want.append(('Display and Console/Console LCC Traffic', display + 1, 1))
web = display + const('CSCFG_LEN_DISPLAY')
want.append(('Web Page/Web Page', web, 1))
for i in range(const('CSCFG_TRAIN_SLOTS')):
    base = const('CSCFG_ADDR_TRAINS') + i * const('CSCFG_LEN_TRAIN_SLOT')
    want.append((f'Active Locomotives/Locomotives[{i}]/DCC Address', base, 2))
    want.append((f'Active Locomotives/Locomotives[{i}]/Address Type', base + 2, 1))
# Accessory Map (Phase 19b): the head, then the lines (config_mem_layout.h).
accy_map = web + const('CSCFG_LEN_WEB')
want.append(('Accessory Map/Keypad Numbering', accy_map, 1))
want.append(('Accessory Map/Refresh at Power On', accy_map + 1, 1))
name_len = const('CSCFG_LEN_MAP_NAME')
for i in range(const('CSCFG_MAP_LINES')):
    base = accy_map + const('CSCFG_LEN_MAP_HEAD') + i * const('CSCFG_LEN_MAP_LINE')
    want.append((f'Accessory Map/Lines[{i}]/Name', base, name_len))
    want.append((f'Accessory Map/Lines[{i}]/Kind', base + name_len, 1))
    want.append((f'Accessory Map/Lines[{i}]/Number', base + name_len + 1, 2))
    want.append((f'Accessory Map/Lines[{i}]/Event A', base + name_len + 3, 8))
    want.append((f'Accessory Map/Lines[{i}]/Event B', base + name_len + 11, 8))
    want.append((f'Accessory Map/Lines[{i}]/Aspect A', base + name_len + 19, 1))
    want.append((f'Accessory Map/Lines[{i}]/Aspect B', base + name_len + 20, 1))
    want.append((f'Accessory Map/Lines[{i}]/Off Packet', base + name_len + 21, 1))
check(name_len + 22 == const('CSCFG_LEN_MAP_LINE'), f'an Accessory Map line holds {name_len + 22} bytes, CSCFG_LEN_MAP_LINE is {const("CSCFG_LEN_MAP_LINE")}')
# Web Screen (Phase 20b): appended after the Accessory Map.
web_screen = accy_map + const('CSCFG_LEN_MAP_HEAD') + const('CSCFG_MAP_LINES') * const('CSCFG_LEN_MAP_LINE')
want.append(('Web Screen/Web Screen', web_screen, 1))
# Trip Scope and Boosters (Phase 16): appended after Web Screen.
trip_scope = web_screen + const('CSCFG_LEN_WEB_SCREEN')
want.append(('Trip Scope/On a Trip', trip_scope, 1))
boosters = trip_scope + const('CSCFG_LEN_TRIP_SCOPE')
want.append(('Boosters/Monitoring', boosters, 1))
for i in range(const('CSCFG_BOOSTER_SLOTS')):
    base = boosters + 1 + i * (const('CSCFG_LEN_BOOSTER_ID') + const('CSCFG_LEN_BOOSTER_NAME'))
    want.append((f'Boosters/Remembered Boosters[{i}]/Node ID', base, const('CSCFG_LEN_BOOSTER_ID')))
    want.append((f'Boosters/Remembered Boosters[{i}]/Name', base + const('CSCFG_LEN_BOOSTER_ID'), const('CSCFG_LEN_BOOSTER_NAME')))
# RailCom Detector (2026-11-27): appended after Boosters.
detector = boosters + 1 + const('CSCFG_BOOSTER_SLOTS') * (const('CSCFG_LEN_BOOSTER_ID') + const('CSCFG_LEN_BOOSTER_NAME'))
want.append(('RailCom Detector/Detector Event ID', detector, const('CSCFG_LEN_DETECTOR')))

for path, addr, size in want:
    check(found.get(path) == (addr, size), f'{path} is at {found.get(path)} in the CDI, the layout says {(addr, size)}')

extra = sorted(set(found) - {w[0] for w in want})
check(not extra, 'no CDI element the layout does not account for' + (f' (unaccounted: {extra})' if extra else ''))

covered = max(a + s for a, s in found.values())
used = detector + const('CSCFG_LEN_DETECTOR')
check(segment_origin.get('RailCom Detector') == detector, 'RailCom Detector starts right after Boosters')
check(segment_origin.get('Web Page') == web, 'Web Page starts right after Display and Console')
check(segment_origin.get('Accessory Map') == accy_map, 'Accessory Map starts right after Web Page')
check(segment_origin.get('Web Screen') == web_screen, 'Web Screen starts right after the Accessory Map')
check(segment_origin.get('Trip Scope') == trip_scope, 'Trip Scope starts right after Web Screen')
check(segment_origin.get('Boosters') == boosters, 'Boosters starts right after Trip Scope')
check(segment_origin.get('Track Meter Sensitivity') == meter_sens, 'Track Meter Sensitivity starts right after WiFi')
check(segment_origin.get('Display and Console') == display, 'Display and Console starts right after Track Meter Sensitivity')
check(const('CSCFG_ADDR_TRAINS') + const('CSCFG_TRAIN_SLOTS') * const('CSCFG_LEN_TRAIN_SLOT') <= const('CSCFG_ADDR_WIFI'), 'Active Locomotives ends before WiFi starts')
check(covered == used, f'the CDI ends at {covered}, CSCFG_LEN_USED is {used}')
check(segment_origin.get('Node') == const('CSCFG_ADDR_NODE') == 0, 'the Node segment starts at 0 (SNIP/ACDI read the name from there)')
check(used + 2 <= const('CSCFG_SPACE_HIGHEST_ADDRESS'), f'CSCFG_SPACE_HIGHEST_ADDRESS ({const("CSCFG_SPACE_HIGHEST_ADDRESS")}) leaves room past the last CDI byte ({used - 1})')

short_bytes = sum(size for path, (addr, size) in found.items() if path.startswith('Short Circuit Protection/'))
check(short_bytes == const('CSCFG_LEN_SHORT'), f'the Short Circuit Protection segment holds {short_bytes} bytes, CSCFG_LEN_SHORT is {const("CSCFG_LEN_SHORT")}')
meter_bytes = sum(size for path, (addr, size) in found.items() if path.startswith('Track Meters/'))
check(meter_bytes == const('CSCFG_LEN_METERS'), f'the Track Meters segment holds {meter_bytes} bytes, CSCFG_LEN_METERS is {const("CSCFG_LEN_METERS")}')
check(const('CSCFG_ADDR_OPTIONS') + const('CSCFG_LEN_OPTIONS') <= const('CSCFG_ADDR_METERS'), 'the Command Station segment ends before Track Meters starts')
gateway_bytes = sum(size for path, (addr, size) in found.items() if path.startswith('DCC Gateway/'))
check(gateway_bytes == const('CSCFG_LEN_GATEWAY'), f'the DCC Gateway segment holds {gateway_bytes} bytes, CSCFG_LEN_GATEWAY is {const("CSCFG_LEN_GATEWAY")}')
check(const('CSCFG_ADDR_METERS') + const('CSCFG_LEN_METERS') <= const('CSCFG_ADDR_GATEWAY'), 'Track Meters ends before DCC Gateway starts')
check(const('CSCFG_ADDR_GATEWAY') + const('CSCFG_LEN_GATEWAY') <= const('CSCFG_ADDR_SHORT'), 'DCC Gateway ends before Short Circuit Protection starts')
check(const('CSCFG_ADDR_SHORT') + const('CSCFG_LEN_SHORT') <= const('CSCFG_ADDR_THROTTLE'), 'Short Circuit Protection ends before Throttle Screen starts')
check(const('CSCFG_ADDR_THROTTLE') + const('CSCFG_THROTTLE_FUNCTIONS') <= const('CSCFG_ADDR_HUB'), 'Throttle Screen ends before LCC Hub starts')
check(const('CSCFG_ADDR_HUB') + const('CSCFG_LEN_HUB') <= const('CSCFG_ADDR_TRAINS'), 'LCC Hub ends before Active Locomotives starts')

# ---- 4. numeric elements vs constants ------------------------------------------------------


def int_element(seg_name, elem_name):
    for seg in cdi.findall('segment'):
        if seg.find('name').text == seg_name:
            for i in seg.findall('int'):
                if i.find('name').text == elem_name:
                    return i
    return None


def check_range(seg_name, elem_name, min_c, max_c, default_c):
    el = int_element(seg_name, elem_name)
    if el is None:
        check(False, f'the {elem_name} element exists')
        return
    for tag, cname in (('min', min_c), ('max', max_c), ('default', default_c)):
        got = el.find(tag).text
        check(int(got) == const(cname), f'{elem_name} <{tag}> is {got}, {cname} is {const(cname)}')


check_range('Command Station', 'RailCom Presence Timeout (ms)', 'CSCFG_PRESENCE_TIMEOUT_MIN_MS', 'CSCFG_PRESENCE_TIMEOUT_MAX_MS', 'CSCFG_PRESENCE_TIMEOUT_DEFAULT_MS')
check_range('Command Station', 'Max Active Locomotives', 'CSCFG_MAX_ACTIVE_LOCOMOTIVES_MIN', 'CSCFG_MAX_ACTIVE_LOCOMOTIVES_MAX', 'CSCFG_MAX_ACTIVE_LOCOMOTIVES_DEFAULT')
check(const('CSCFG_MAX_ACTIVE_LOCOMOTIVES_MAX') == const_from(openlcb_user_config, 'USER_DEFINED_TRAIN_NODE_COUNT'),
      "Max Active Locomotives' CDI <max> equals the compiled train node pool (openlcb_user_config.h)")
check_range('Track Meters', 'Supply Voltage (0.1 V)', 'CSCFG_METERS_SUPPLY_MIN_DV', 'CSCFG_METERS_SUPPLY_MAX_DV', 'CSCFG_METERS_SUPPLY_DEFAULT_DV')
check_range('Track Meters', 'Report Interval (s)', 'CSCFG_METERS_INTERVAL_MIN_S', 'CSCFG_METERS_INTERVAL_MAX_S', 'CSCFG_METERS_INTERVAL_DEFAULT_S')
check_range('Track Meter Sensitivity', 'Current Sensitivity (mA)', 'CSCFG_METER_SENS_CURRENT_MIN_MA', 'CSCFG_METER_SENS_CURRENT_MAX_MA', 'CSCFG_METER_SENS_CURRENT_DEFAULT_MA')
check_range('Track Meter Sensitivity', 'Voltage Sensitivity (0.1 V)', 'CSCFG_METER_SENS_VOLTAGE_MIN_DV', 'CSCFG_METER_SENS_VOLTAGE_MAX_DV', 'CSCFG_METER_SENS_VOLTAGE_DEFAULT_DV')
check_range('DCC Gateway', 'Pulse Time (ms)', 'CSCFG_GATEWAY_PULSE_MIN_MS', 'CSCFG_GATEWAY_PULSE_MAX_MS', 'CSCFG_GATEWAY_PULSE_DEFAULT_MS')
check_range('DCC Gateway', 'Queue Time Limit (s)', 'CSCFG_GATEWAY_QUEUE_MIN_S', 'CSCFG_GATEWAY_QUEUE_MAX_S', 'CSCFG_GATEWAY_QUEUE_DEFAULT_S')
check(const('CSCFG_GATEWAY_PULSE_MIN_MS') > 0, 'the DCC Gateway pulse time cannot be 0 (0 marks an image from before the segment, config_mem_layout.h)')
check_range('Short Circuit Protection', 'Trip Current (mA)', 'CSCFG_TRIP_CURRENT_MIN_MA', 'CSCFG_TRIP_CURRENT_MAX_MA', 'CSCFG_TRIP_CURRENT_DEFAULT_MA')
check_range('Short Circuit Protection', 'Trip Time (ms)', 'CSCFG_TRIP_TIME_MIN_MS', 'CSCFG_TRIP_TIME_MAX_MS', 'CSCFG_TRIP_TIME_DEFAULT_MS')
check_range('Short Circuit Protection', 'Retry Count', 'CSCFG_RETRY_COUNT_MIN', 'CSCFG_RETRY_COUNT_MAX', 'CSCFG_RETRY_COUNT_DEFAULT')
check_range('Short Circuit Protection', 'Retry Delay (s)', 'CSCFG_RETRY_DELAY_MIN_S', 'CSCFG_RETRY_DELAY_MAX_S', 'CSCFG_RETRY_DELAY_DEFAULT_S')

# Reset Control: the map may offer exactly the values the firmware acts on, and default to Normal.
reset_flag = [i for seg in cdi.findall('segment') if seg.find('name').text == 'Reset Control' for i in seg.findall('int')]
if len(reset_flag) != 1:
    check(False, 'the Reset Control segment has exactly one int')
else:
    offered = sorted(int(r.find('property').text) for r in reset_flag[0].find('map').findall('relation'))
    known = sorted([const('CSCFG_RESET_NORMAL'), const('CSCFG_RESET_NEW_EVENT_IDS'), const('CSCFG_RESET_FACTORY_DEFAULTS')])
    check(offered == known, f'Reset Control offers {offered}, the firmware acts on {known}')
    check(int(reset_flag[0].find('default').text) == const('CSCFG_RESET_NORMAL'), 'Reset Control defaults to CSCFG_RESET_NORMAL')

# Short Circuit Protection's action: exactly the two choices the firmware knows, defaulting to
# "stay off" (a short circuit must not bring the power back unless the user asked for retries).
action = int_element('Short Circuit Protection', 'Action After a Trip')
if action is None:
    check(False, 'the Action After a Trip element exists')
else:
    offered = sorted(int(r.find('property').text) for r in action.find('map').findall('relation'))
    known = sorted([const('CSCFG_SHORT_STAY_OFF'), const('CSCFG_SHORT_RETRY')])
    check(offered == known, f'Action After a Trip offers {offered}, the firmware acts on {known}')
    check(int(action.find('default').text) == const('CSCFG_SHORT_STAY_OFF'), 'Action After a Trip defaults to CSCFG_SHORT_STAY_OFF')

# Track Meters on/off: exactly the two values the firmware knows, defaulting to on (0, which is
# also what an image from before the segment existed holds -- config_mem_layout.h).
reports = int_element('Track Meters', 'Reports')
if reports is None:
    check(False, 'the Track Meters Reports element exists')
else:
    offered = sorted(int(r.find('property').text) for r in reports.find('map').findall('relation'))
    known = sorted([const('CSCFG_METERS_ON'), const('CSCFG_METERS_OFF')])
    check(offered == known, f'Track Meters Reports offers {offered}, the firmware acts on {known}')
    check(int(reports.find('default').text) == const('CSCFG_METERS_ON') == 0, 'Track Meters Reports defaults to CSCFG_METERS_ON, which is 0')

# DCC Gateway mode: exactly the three values the firmware knows, defaulting to on with off packets.
gw_mode = int_element('DCC Gateway', 'Mode')
if gw_mode is None:
    check(False, 'the DCC Gateway Mode element exists')
else:
    offered = sorted(int(r.find('property').text) for r in gw_mode.find('map').findall('relation'))
    known = sorted([const('CSCFG_GATEWAY_ON_PULSE'), const('CSCFG_GATEWAY_ON_NO_OFF'), const('CSCFG_GATEWAY_OFF')])
    check(offered == known, f'DCC Gateway Mode offers {offered}, the firmware acts on {known}')
    check(int(gw_mode.find('default').text) == const('CSCFG_GATEWAY_ON_PULSE'), 'DCC Gateway Mode defaults to CSCFG_GATEWAY_ON_PULSE')

# Throttle Screen: every function offers exactly latching/momentary, and the defaults are the
# firmware's (F1 and F2 momentary). 0 must not be a value: it marks an image from before the segment.
fn_elems = [i for seg in cdi.findall('segment') if seg.find('name').text == 'Throttle Screen' for i in seg.findall('int')]
check(len(fn_elems) == const('CSCFG_THROTTLE_FUNCTIONS'), f'the Throttle Screen segment has {len(fn_elems)} functions')
for fn, el in enumerate(fn_elems):
    offered = sorted(int(r.find('property').text) for r in el.find('map').findall('relation'))
    known = sorted([const('CSCFG_FN_LATCHING'), const('CSCFG_FN_MOMENTARY')])
    check(offered == known and 0 not in offered, f'Throttle Screen F{fn} offers {offered}, the firmware acts on {known}')
    want_default = const('CSCFG_FN_MOMENTARY') if fn in (1, 2) else const('CSCFG_FN_LATCHING')
    check(int(el.find('default').text) == want_default, f'Throttle Screen F{fn} defaults to {want_default} (CSCFG_FN_MOMENTARY_DEFAULT_MASK)')

# LCC Hub's USB port: exactly the two values the firmware knows, defaulting to the console (0, which
# is also what an image from before the segment holds).
usb = int_element('LCC Hub', 'USB Port')
if usb is None:
    check(False, 'the LCC Hub USB Port element exists')
else:
    offered = sorted(int(r.find('property').text) for r in usb.find('map').findall('relation'))
    known = sorted([const('CSCFG_USB_CONSOLE'), const('CSCFG_USB_HUB')])
    check(offered == known, f'LCC Hub USB Port offers {offered}, the firmware acts on {known}')
    check(int(usb.find('default').text) == const('CSCFG_USB_CONSOLE') == 0, 'LCC Hub USB Port defaults to CSCFG_USB_CONSOLE, which is 0')

# WiFi: exactly the three values the firmware knows (Off, On, Access Point since Phase 17c),
# defaulting to what the firmware loads (On since 17c).
wifi = int_element('WiFi', 'WiFi')
if wifi is None:
    check(False, 'the WiFi on/off element exists')
else:
    offered = sorted(int(r.find('property').text) for r in wifi.find('map').findall('relation'))
    known = sorted([const('CSCFG_WIFI_OFF'), const('CSCFG_WIFI_ON'), const('CSCFG_WIFI_AP')])
    check(offered == known, f'WiFi offers {offered}, the firmware acts on {known}')
    check(int(wifi.find('default').text) == const('CSCFG_WIFI_DEFAULT'), 'WiFi defaults to CSCFG_WIFI_DEFAULT')

# Display and Console: each byte offers exactly the two values the firmware knows, and defaults to
# what the firmware loads: 12 hour (0), and since 2026-10-13 the console traffic hidden
# (CSCFG_TRAFFIC_DEFAULT; shown, 0, before).
for elem_name, values, default in (('Clock Format', ('CSCFG_CLOCK_12H', 'CSCFG_CLOCK_24H'), 'CSCFG_CLOCK_12H'),
                                   ('Console LCC Traffic', ('CSCFG_TRAFFIC_SHOW', 'CSCFG_TRAFFIC_HIDE'), 'CSCFG_TRAFFIC_DEFAULT')):
    el = int_element('Display and Console', elem_name)
    if el is None:
        check(False, f'the {elem_name} element exists')
        continue
    offered = sorted(int(r.find('property').text) for r in el.find('map').findall('relation'))
    known = sorted(const(v) for v in values)
    check(offered == known, f'{elem_name} offers {offered}, the firmware acts on {known}')
    check(int(el.find('default').text) == const(default), f'{elem_name} defaults to {default}')

# Web Page (Phase 17d): exactly the three values the firmware knows, defaulting to Open.
web_mode = int_element('Web Page', 'Web Page')
if web_mode is None:
    check(False, 'the Web Page element exists')
else:
    offered = sorted(int(r.find('property').text) for r in web_mode.find('map').findall('relation'))
    known = sorted([const('CSCFG_WEB_OPEN'), const('CSCFG_WEB_SETTINGS'), const('CSCFG_WEB_CLOSED')])
    check(offered == known, f'Web Page offers {offered}, the firmware acts on {known}')
    check(int(web_mode.find('default').text) == const('CSCFG_WEB_DEFAULT'), 'Web Page defaults to CSCFG_WEB_DEFAULT')

# Web Screen (Phase 20b): exactly the three values the firmware knows, defaulting to View Only.
screen_mode = int_element('Web Screen', 'Web Screen')
if screen_mode is None:
    check(False, 'the Web Screen element exists')
else:
    offered = sorted(int(r.find('property').text) for r in screen_mode.find('map').findall('relation'))
    known = sorted([const('CSCFG_SCREEN_VIEW'), const('CSCFG_SCREEN_TOUCH'), const('CSCFG_SCREEN_OFF')])
    check(offered == known, f'Web Screen offers {offered}, the firmware acts on {known}')
    check(int(screen_mode.find('default').text) == const('CSCFG_SCREEN_DEFAULT'), 'Web Screen defaults to CSCFG_SCREEN_DEFAULT')

# Trip Scope and Boosters (Phase 16): exactly the two values the firmware knows, defaulting to 0.
for seg_name, elem_name, values, default in (('Trip Scope', 'On a Trip', ('CSCFG_TRIP_SCOPE_DISTRICT', 'CSCFG_TRIP_SCOPE_LAYOUT'), 'CSCFG_TRIP_SCOPE_DEFAULT'),
                                             ('Boosters', 'Monitoring', ('CSCFG_BOOSTERS_ON', 'CSCFG_BOOSTERS_OFF'), 'CSCFG_BOOSTERS_DEFAULT')):
    el = int_element(seg_name, elem_name)
    if el is None:
        check(False, f'the {seg_name} {elem_name} element exists')
        continue
    offered = sorted(int(r.find('property').text) for r in el.find('map').findall('relation'))
    known = sorted(const(v) for v in values)
    check(offered == known, f'{seg_name} {elem_name} offers {offered}, the firmware acts on {known}')
    check(int(el.find('default').text) == const(default) == 0, f'{seg_name} {elem_name} defaults to {default}, which is 0')
boosters_seg = [seg for seg in cdi.findall('segment') if seg.find('name').text == 'Boosters']
booster_lines = boosters_seg[0].find('group') if boosters_seg else None
check(booster_lines is not None and int(booster_lines.get('replication')) == const('CSCFG_BOOSTER_SLOTS'),
      'Boosters has CSCFG_BOOSTER_SLOTS remembered lines')

# Accessory Map (Phase 19b): each choice offers exactly the values the firmware knows, and every
# default is 0, which is what the firmware's defaults write (config_mem_layout.h).
map_seg = [seg for seg in cdi.findall('segment') if seg.find('name').text == 'Accessory Map']
map_lines = map_seg[0].find('group') if map_seg else None
check(map_lines is not None and int(map_lines.get('replication')) == const('CSCFG_MAP_LINES'),
      'the Accessory Map has CSCFG_MAP_LINES lines')
for parent, elem_name, values in ((map_seg[0] if map_seg else None, 'Keypad Numbering', ('CSCFG_MAP_NUMBERING_LCC', 'CSCFG_MAP_NUMBERING_JMRI')),
                                  (map_seg[0] if map_seg else None, 'Refresh at Power On', ('CSCFG_MAP_REFRESH_OFF', 'CSCFG_MAP_REFRESH_ON')),
                                  (map_lines, 'Kind', ('CSCFG_MAP_KIND_UNUSED', 'CSCFG_MAP_KIND_BASIC', 'CSCFG_MAP_KIND_EXTENDED')),
                                  (map_lines, 'Off Packet', ('CSCFG_MAP_OFF_AS_MODE', 'CSCFG_MAP_OFF_ALWAYS', 'CSCFG_MAP_OFF_NEVER'))):
    el = None if parent is None else next((i for i in parent.findall('int') if i.find('name').text == elem_name), None)
    if el is None:
        check(False, f'the Accessory Map {elem_name} element exists')
        continue
    offered = sorted(int(r.find('property').text) for r in el.find('map').findall('relation'))
    known = sorted(const(v) for v in values)
    check(offered == known, f'Accessory Map {elem_name} offers {offered}, the firmware acts on {known}')
    check(int(el.find('default').text) == const(values[0]) == 0, f'Accessory Map {elem_name} defaults to {values[0]}, which is 0')
if map_lines is not None:
    number = next((i for i in map_lines.findall('int') if i.find('name').text == 'Number'), None)
    check(number is not None and int(number.find('max').text) == const('CSCFG_MAP_NUMBER_MAX') == const('CSCFG_MAP_BASIC_MAX')
          and int(number.find('min').text) == 0, 'Accessory Map Number is 0 to CSCFG_MAP_NUMBER_MAX (= CSCFG_MAP_BASIC_MAX)')

# The resume option's default must be the "stay stopped" value.
resume = [i for seg in cdi.findall('segment') for i in seg.findall('int') if i.find('name').text == 'Behavior After Power Returns'][0]
check(int(resume.find('default').text) == const('CSCFG_RESUME_STAY_STOPPED'), 'behavior-after-power default is CSCFG_RESUME_STAY_STOPPED')

print()
print('ALL CHECKS PASSED' if not failures else f'{len(failures)} CHECK(S) FAILED')
sys.exit(1 if failures else 0)
