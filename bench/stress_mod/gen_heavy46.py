"""T10. Generate ONE local, isolated Stellaris 4.6.2 scenario from heavy46_2280.

No install, launcher changes or Workshop writes. The case directory must not exist.
To stage: use its input save and mod descriptor through game_session.py; after boot
let the init fire and verify actual participants/slots before taking measurements.
"""
from pathlib import Path
import argparse
import hashlib
import json
import re
import zipfile

PARENT_SHA = 'f8926266621b9064e1f56a879a273c706b26f0367e8ba3ce0dbcda11c6ba9ad3'
CASES = ('a1', 'a3', 'b1', 'b3', 'n1', 'n3', 'e1', 'e3', 'm7', 'm14', 'm30')
LEFT, RIGHT = 16777218, 16777222
HOMES = (125, 168, 207)
ACTIVE = (50335327, 67110405)
TITAN = 436218334
TH = 'touhou_sky_control_ship_petascale'
AC = 'ACOT_PERDITION_BEAM_COSMO'
Z = 't10lab'
N = 13
SQUADS = 6
MOVERS = 120


def digest(data):
    return hashlib.sha256(data).hexdigest()


def section(data, name):
    a = data.index(b'{', data.index(b'\n' + name.encode() + b'=')) + 1
    return a, data.index(b'\n}', a)


RECORD = re.compile(rb'\n\t(\d+)=\s*\{(.*?)\n\t}', re.S)


def records(data, name):
    a, b = section(data, name)
    return {int(m[1]): m[2] for m in RECORD.finditer(data, a, b)}


def tag(data, name, tags, hours):
    # Label only the chosen IDs on a private copy. The flags have no meaning to
    # the regular game. No scripted command is added to a pre-existing fleet.
    a, b = section(data, name)
    found = set()

    def one(m):
        n = int(m[1])
        if n not in tags:
            return m[0]
        found.add(n)
        v = m[2]
        hit = re.search(rb'\n\t\tflags=\s*\{', v)
        item = f'\n\t\t\tt10_{tags[n]}={hours}'.encode()
        if hit:
            v = v[:hit.end()] + item + v[hit.end():]
        else:
            v += b'\n\t\tflags=\n\t\t{' + item + b'\n\t\t}'
        return b'\n\t' + m[1] + b'=\n\t{' + v + b'\n\t}'

    chunk = RECORD.sub(one, data[a:b])
    if found != set(tags):
        raise ValueError('missing target ID')
    return data[:a] + chunk + data[b:]


def braces(text, k):
    # Quoted strings and comments have no structural braces.
    pos = text.index('{', k)
    depth = 0
    for m in re.finditer(r'"(?:\\.|[^"\\])*"|#[^\r\n]*|[{}]', text[pos:]):
        if m[0] == '{':
            depth += 1
        elif m[0] == '}':
            depth -= 1
            if not depth:
                return pos + m.end()
    raise ValueError('unterminated script block')


def no_area(path, name):
    text = path.read_text(encoding='utf-8-sig')
    matches = [m for m in re.finditer(r'(?m)^weapon_component_template\s*=\s*\{', text)
               if re.search(r'\bkey\s*=\s*"?' + re.escape(name) + r'"?(?=\s)', text[m.start():m.end()+210])]
    if len(matches) != 1:
        raise ValueError(f'check weapon {name}: {len(matches)} definitions')
    k = matches[0].start()
    part = text[k:braces(text, k)]
    hit = re.search(r'\bon_hit\s*=\s*\{', part)
    if not hit or 'every_ship_in_system' not in part[hit.start():braces(part, hit.start())]:
        raise ValueError('weapon changed: ' + name)
    new = part[:hit.start()] + part[braces(part, hit.start()):]
    return re.sub(r'(\bkey\s*=\s*"?)' + re.escape(name), r'\1T10_' + name, new, count=1)


def design(row, label, gun=None):
    text = row.decode('utf8')
    start = text.index('ship_size=')
    end = text.index('\n\t\t\t}', start)
    text = text[start:end]
    if gun:
        if text.count('slot="TITANIC_01"') != 1:
            raise ValueError('not a single T-slot hull')
        text = re.sub(r'(slot="TITANIC_01"\s+template=)"[^"]+"', r'\1"' + gun + '"', text)
        text, count = re.subn(r'required_component="[^"]*REACTOR[^"]*"', 'required_component="T10_REACTOR"', text)
        if count != 1:
            raise ValueError('missing original reactor')
    return 'ship_design = {\n name = "' + label + '"\n ' + text + '\n}\n'


def active_designs(data):
    fleets = records(data, 'fleet')
    countries = records(data, 'country')
    ships = records(data, 'ships')
    evidence = []
    for idx, country in enumerate([LEFT, RIGHT]):
        body = countries[country]
        if b'\n\t\ttype="default"' not in body:
            raise ValueError('regular empire not found')
        owned = re.search(rb'\n\t\t\towned_fleets=\s*\{(.*?)\n\t\t\t}', body, re.S)[1]
        ids = {int(i) for i in re.findall(rb'\bfleet=(\d+)', owned)}
        ids = {i for i in ids if b'ship_class=shipclass_military\n' in fleets[i]}
        matches = []
        for ship_id, row in ships.items():
            m = re.search(rb'\n\t\tfleet=(\d+)', row)
            if not m or int(m[1]) not in ids:
                continue
            if re.search(rb'\bdesign=' + str(ACTIVE[idx]).encode() + rb'\b', row):
                matches.append([int(m[1]), ship_id])
        if not matches:
            raise ValueError('required design is not in active service')
        evidence.append(dict(country=country, design=ACTIVE[idx], fleet_ship=matches))
    war = records(data, 'war')[16777222]
    first, second = war.split(b'\n\t\tdefenders=', 1)
    if (b'country=16777218\n' not in first or
            b'country=16777222\n' not in second.split(b'\n\t\t}', 1)[0]):
        raise ValueError('not already at war')
    return evidence


def effect(n, text):
    return f"""
country_event = {{
 id = {Z}.{n}
 hide_window = yes
 is_triggered_only = yes
 immediate = {{
 {text}
 }}
}}
"""


def jump(n, days):
    return f'country_event = {{ id = {Z}.{n} days = {days} }}'


def fleet_ship(design_name, count):
    return f'while = {{ count = {count} create_ship = {{ name = random design = "{design_name}" prefix = no }} }}'


def location(field, angle, radius):
    return f'set_location = {{ target = event_target:t10_star{field} distance = {radius} angle = {angle} }}'


def fight_unit(side, number, fields, design_name, kind, radius):
    field = number % fields
    flag = f't10_{side}_{number}'
    actor = 'sbtg_crisis_country' if design_name == 'native' else 't10_' + side
    # Same deployment for the no-area control. The artillery computers open
    # the range after contact; verify both on-hit modifiers after the window.
    pos = location(field, 0 if side == 'left' else 180, radius)
    spawn = 'create_origin_outsider_ships = yes' if design_name == 'native' else fleet_ship(design_name, N)
    repair = '' if design_name == 'native' else f"""
    if = {{
      limit = {{ num_ships < {N} }}
      while = {{ count = {N} if = {{ limit = {{ num_ships < {N} }}
        create_ship = {{ name = random design = "{design_name}" prefix = no }}
      }} }}
    }}"""
    hold = """every_owned_ship = { limit = { NOT = { has_modifier = t10_line } }
        add_modifier = { modifier = t10_line days = -1 } }"""
    if kind == 'e' and side == 'left':
        hold = hold.replace('t10_line', 't10_vs_crisis')
    return f"""
 event_target:{actor} = {{
   if = {{
      limit = {{ any_owned_fleet = {{ has_fleet_flag = {flag} }} }}
      random_owned_fleet = {{
        limit = {{ has_fleet_flag = {flag} }}
        {repair}
        if = {{ limit = {{ is_in_combat = no }} {pos} }}
        {hold}
      }}
   }}
   else = {{
      create_fleet = {{
        name = "T10_{side}_{number}"
        settings = {{ spawn_debris = no uses_naval_capacity = no can_upgrade = no
                     can_change_composition = no can_disband = no can_change_leader = no }}
        effect = {{
          set_owner = event_target:{actor}
          set_fleet_flag = {flag}
          set_fleet_flag = t10_squad
          {spawn}
          {pos}
          set_fleet_stance = aggressive
          set_aggro_range_measure_from = return_point
          set_aggro_range = 450
          {hold}
        }}
      }}
   }}
 }}"""


def battles(scene, radius):
    kind, fields = scene[0], int(scene[1])
    setup = ''
    if kind == 'e':
        setup = 'country_event = { id = sofe_setup.1 }'
    # These are explicit global designs. The scripted creation does not need to
    # grant origin-restricted technologies to a potentially ineligible empire.
    start = jump(3, 2) + '\n' + jump(4, 3)
    if kind == 'e':
        start += '\n' + jump(5, 5) + '\n' + jump(6, 6)
    text = effect(2, setup + '\n' + start)
    # Replenish the two halves on alternating days, never order an untagged fleet.
    for off in range(2):
        batch = ''
        for i in range(off, SQUADS, 2):
            batch += fight_unit('left', i, fields, 'T10_left', kind, radius)
            if kind != 'e':
                batch += fight_unit('right', i, fields, 'T10_right', kind, radius)
        if kind == 'e':
            batch = 'if = { limit = { exists = event_target:sbtg_crisis_country }\n' + batch + '\n}'
            # Allow the empire's hull modifier to be applied before the native
            # crisis garrisons fire. The crisis itself is created by sofe_setup.
            native = ''.join(fight_unit('right', i, fields, 'native', kind, radius)
                             for i in range(off, SQUADS, 2))
            text += effect(5 + off, 'if = { limit = { exists = event_target:sbtg_crisis_country }\n'
                           + native + '\n}\n' + jump(5 + off, 2))
        text += effect(3 + off, batch + '\n' + jump(3 + off, 2))
    return text


def wave(period):
    init = """
 create_country = {
   name = "T10_Couriers"
   type = nice_faction
   auto_delete = no
   flag = { icon = { category = "pirate" file = "flag_pirate_7.dds" }
     background = { category = "backgrounds" file = "00_solid.dds" }
     colors = { "green" "green" "null" "null" } }
 }
 last_created_country = {
   save_global_event_target_as = t10_couriers
   set_country_flag = t10_couriers
   every_system = { event_target:t10_couriers = { set_visited = prev } }
   give_technology = { tech = tech_hyper_drive_1 message = no }
   while = {
     count = %d
     create_fleet = {
        name = "T10_courier"
        settings = { can_change_composition = no can_disband = no can_upgrade = no uses_naval_capacity = no }
        effect = {
           set_owner = event_target:t10_couriers
           set_fleet_flag = t10_courier
           create_ship = { name = random design = "T10_left" prefix = no }
           set_location = { target = event_target:t10_star0 distance = 25 angle = random }
           set_fleet_stance = passive
        }
     }
   }
 }
 country_event = { id = t10lab.7 days = 2 }
""" % MOVERS
    text = effect(2, init)
    for f in [1, 2]:
        text += effect(6 + f, f"""
 set_global_flag = t10_sent{f}
 event_target:t10_couriers = {{
   every_owned_fleet = {{
     limit = {{ has_fleet_flag = t10_courier is_in_combat = no }}
     set_fleet_flag = t10_issued{f}
     clear_fleet_actions = this
     queue_actions = {{ move_to = event_target:t10_system{f} }}
   }}
 }}
 log = "T10 courier target {f}"
 {jump(9-f, period)}
""")
    return text


def generate(scene, parent, work, dest, radius=18):
    if scene not in CASES or radius not in (18, 110):
        raise ValueError('unrecognized scenario or deployment radius')
    raw = parent.read_bytes()
    if digest(raw) != PARENT_SHA:
        raise ValueError('expected the T9 official heavy46_2280 save')
    if dest.exists():
        raise FileExistsError(dest)
    with zipfile.ZipFile(parent) as z:
        meta = z.read('meta')
        t = z.read('gamestate')
    proof = active_designs(t)
    designs = records(t, 'ship_design')
    label = 't10_' + scene
    desc = f'name="T10 {scene}"\nversion="1"\nsupported_version="4.6.*"\n'
    write = {'descriptor.mod': desc, 'common/on_actions/zz_t10.txt':
             'on_single_player_save_game_load = { events = { t10lab.1 } }\n'}
    events = """
namespace = t10lab
event = {
 id = t10lab.1
 hide_window = yes
 is_triggered_only = yes
 trigger = { NOT = { has_global_flag = t10_started } }
 immediate = {
    set_global_flag = t10_started
    every_country = {
      limit = { has_country_flag = t10_right }
      save_global_event_target_as = t10_right
    }
"""
    for i in range(len(HOMES)):
        events += f"""
    every_system = {{
      limit = {{ has_star_flag = t10_place{i} }}
      save_global_event_target_as = t10_system{i}
      random_system_planet = {{ limit = {{ is_star = yes }} save_global_event_target_as = t10_star{i} }}
    }}"""
    events += """
    every_country = {
      limit = { has_country_flag = t10_left }
      save_global_event_target_as = t10_left
      country_event = { id = t10lab.2 days = 2 }
    }
 }
}
"""
    if scene[0] == 'm':
        events += wave(int(scene[1:]))
    else:
        events += battles(scene, radius)
        hull_boost = 500 if scene[0] == 'e' else 100
        write['common/static_modifiers/zz_t10.txt'] = (
            f't10_line = {{ ship_disengage_chance_mult = -1 ship_hull_mult = {hull_boost} ship_armor_mult = 10 }}\n')
        if scene[0] == 'e':
            # The normal battleships otherwise die before both cooldown cohorts spawn.
            write['common/static_modifiers/zz_t10.txt'] += (
                't10_vs_crisis = { ship_disengage_chance_mult = -1 ship_hull_mult = 50000 ship_armor_mult = 10 }\n')
    custom = ''
    if scene[0] in 'bn':
        # Both variants use the same reactor and loadout; only the two AoE blocks differ.
        custom = """utility_component_template = {
 key = "T10_REACTOR" size = small icon = "GFX_ship_part_dark_matter_power_core_dm"
 component_set = "power_core" power = 100000 hidden = yes ai_weight = { weight = 0 }
}\n"""
        if scene[0] == 'n':
            custom += no_area(work/'1834433554/common/component_templates/spth_event_components.txt', TH) + '\n'
            custom += no_area(work/'1419304439/common/component_templates/acot_0_components_cosmo.txt', AC) + '\n'
        write['common/component_templates/zz_t10.txt'] = custom
    ships = ''
    for i, side in enumerate(('left', 'right')):
        if i and scene[0] in 'em':
            continue
        hull, gun = ACTIVE[i], None
        if scene[0] == 'e':
            hull = 201337307
        if scene[0] in 'bn':
            hull = TITAN
            gun = ('T10_' if scene[0] == 'n' else '') + [TH, AC][i]
        ships += design(designs[hull], 'T10_' + side, gun)
    write['common/global_ship_designs/zz_t10.txt'] = ships
    write['events/zz_t10.txt'] = events
    t = tag(t, 'galactic_object', dict(zip(HOMES, ['place0','place1','place2'])), 63499200)
    t = tag(t, 'country', {LEFT: 'left', RIGHT: 'right'}, 63499200)
    mod = dest/'payload'
    for location, text in write.items():
        if text.count('{') != text.count('}'):
            raise ValueError('unbalanced generated text ' + location)
    dest.mkdir(parents=True, exist_ok=False)
    for location, text in write.items():
        target = mod/location
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(text, encoding='utf-8', newline='\n')
    (dest/(label+'.mod')).write_text(desc+'path="'+mod.resolve().as_posix()+'"\n', encoding='utf-8')
    with zipfile.ZipFile(dest/(label+'.sav'),'x',compression=zipfile.ZIP_DEFLATED,compresslevel=2)as z:
        z.writestr('meta',meta)
        z.writestr('gamestate',t)
    doc = dict(parent=str(parent), date='2280.01.01', sha256=PARENT_SHA, scene=scene,
               actors=proof, systems=HOMES, squads_per_side=SQUADS, ships_per_squad=N, radius=radius,
               movement_fleets=MOVERS if scene.startswith('m') else None,
               generated_designs=ships, files={f:digest(s.encode('utf8')) for f,s in write.items()})
    (dest/'inputs.json').write_text(json.dumps(doc, ensure_ascii=False, indent=2), encoding='utf8')


if __name__ == '__main__':
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('scene', choices=CASES)
    p.add_argument('--parent', type=Path, required=True)
    p.add_argument('--workshop', type=Path, required=True)
    p.add_argument('--out', type=Path, required=True)
    p.add_argument('--radius', type=int, choices=[18, 110], default=18,
                   help='initial offset from the star; use the same value for both members of a comparison')
    args = p.parse_args()
    generate(args.scene, args.parent, args.workshop, args.out, args.radius)
