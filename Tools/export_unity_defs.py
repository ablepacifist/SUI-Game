"""Converts the Unity project's definition assets .asset YAML, into SUIGame JSON definitions.

Usage:  python -I Tools/export_unity_defs.py "E:/Unity/my game/SUI Game" Content/SUI/Data

What it does, see Docs/phase_1.md section 4:
  - every ScriptableObject definition under Assets/_Project/Content becomes Content/SUI/Data/<folder>/<id>.json
  - field names lose their leading underscore, so _lengthMeters becomes lengthMeters
  - references to other definitions become their ID strings
  - spatial vectors and quaternions are converted from Unity axes - x right, y up, z forward
    to Unreal axes - X forward, Y right, Z up. A vector x, y, z becomes z, x, y and a quaternion x, y, z, w becomes z, x, y, w
  - enum integers become enum names. Colours stay {r, g, b, a}
  - VisualSet entries pointing at greybox prefabs become data-driven greybox specs made of primitives and markers
Re-runnable: output files are overwritten. Nothing in the Unity project is changed.
"""
import json, math, os, re, sys
import yaml

ENUMS = {
    'shipClass': ['Fighter', 'Bomber', 'Interceptor', 'Corvette', 'Frigate', 'Carrier', 'Battleship', 'Cruiser', 'Titan'],
    'role': ['Fighter', 'Bomber', 'Interceptor', 'Corvette', 'Frigate', 'Carrier', 'Battleship', 'Cruiser', 'Titan'],
    'armorType': ['Unarmored', 'Light', 'Medium', 'Heavy', 'Capital'],
    'damageType': ['Laser', 'Ion', 'Kinetic', 'Torpedo', 'Explosive', 'LightLaser'],
    'targetPriority': ['Any', 'AntiFighter', 'AntiCapital'],
    'targetType': ['Self', 'Friendly', 'Enemy', 'Area', 'Directional'],
    'kind': ['Planet', 'Moon', 'Asteroid'],
    'boundsMode': ['LegacyCylinder', 'PlanetShell'],
    'shape': ['Flash', 'Ring', 'Sparks', 'Streak'],
    'synth': ['None', 'Laser', 'HeavyLaser', 'Ion', 'Torpedo', 'ShieldHit', 'HullHit', 'ExplosionSmall',
              'ExplosionLarge', 'Hyperspace', 'Ability'],
}
# Fields whose integer value is an enum only in a given parent context.
CONTEXT_ENUMS = {
    ('HardpointSlot', 'type'): ['Weapon', 'ShieldGenerator', 'Engine', 'Hangar', 'Sensor'],
    ('StartingUnit', 'orientation'): ['LegacyYaw', 'Explicit', 'FaceEnemyTangent'],
}

FOLDERS = {
    'ShipDefinition': ('Ship', 'ships'), 'HardpointLayout': ('HardpointLayout', 'layouts'),
    'WeaponDefinition': ('Weapon', 'weapons'), 'ProjectileDefinition': ('Projectile', 'projectiles'),
    'SquadronDefinition': ('Squadron', 'squadrons'), 'FormationDefinition': ('Formation', 'formations'),
    'FactionDefinition': ('Faction', 'factions'), 'FleetRoster': ('FleetRoster', 'rosters'),
    'AbilityDefinition': ('Ability', 'abilities'), 'AiProfile': ('AiProfile', 'ai'),
    'BattleMap': ('BattleMap', 'maps'), 'EffectsCatalog': ('EffectsCatalog', 'effects'),
    'CombatRules': ('CombatRules', 'profiles'), 'DamageTable': ('DamageTable', 'profiles'),
    'ScaleProfile': ('ScaleProfile', 'profiles'), 'ProjectileVisualCatalog': ('ProjectileVisualCatalog', 'profiles'),
    'VisualSet': ('VisualSet', 'visualsets'),
}
# Unity YAML writes booleans as 0/1.
BOOL_FIELDS = {'isFlagship', 'definesLocalFrame', 'routeAround', 'bypassesShields', 'isHoming', 'focusFire',
               'targetShieldGenerators', 'counterPick', 'huntFlagship', 'useAbilities', 'shieldHitsDelayRegen',
               'autoFitToLength'}
# Unity-only fields with no meaning in Unreal - asset references to Unity materials, sprites, clips.
DROP_FIELDS = {'skybox', 'icon', 'clip', 'material', 'spawnAnchors'}

PRIMITIVES = {10202: 'Cube', 10206: 'Cylinder', 10207: 'Sphere'}
BUILTIN_GUID = '0000000000000000e000000000000000'


def load_unity_yaml(path):
    """Returns [(classId, fileId, body_dict)] for every document in a Unity YAML file."""
    text = open(path, encoding='utf-8').read()
    docs, header = [], None
    chunks = re.split(r'^--- !u!(\d+) &(-?\d+).*$', text, flags=re.M)
    # chunks: [preamble, cls, fid, body, cls, fid, body...]
    for i in range(1, len(chunks), 3):
        cls, fid, body = int(chunks[i]), int(chunks[i + 1]), chunks[i + 2]
        data = yaml.safe_load(body) or {}
        (kind, value), = data.items()
        docs.append((cls, fid, kind, value))
    return docs


def unity_to_ue_vec(v):
    return {'x': v['z'], 'y': v['x'], 'z': v['y']}


def unity_to_ue_quat(q):
    return {'x': q['z'], 'y': q['x'], 'z': q['y'], 'w': q['w']}


def quat_mul(a, b):
    ax, ay, az, aw = a
    bx, by, bz, bw = b
    return (aw * bx + ax * bw + ay * bz - az * by,
            aw * by - ax * bz + ay * bw + az * bx,
            aw * bz + ax * by - ay * bx + az * bw,
            aw * bw - ax * bx - ay * by - az * bz)


def unity_euler_to_quat(e):
    """Unity Quaternion.Euler(x, y, z): applied z, then x, then y, so q = qy * qx * qz."""
    def axis(ax, deg):
        h = math.radians(deg) / 2
        s = math.sin(h)
        return (ax[0] * s, ax[1] * s, ax[2] * s, math.cos(h))
    qx, qy, qz = axis((1, 0, 0), e['x']), axis((0, 1, 0), e['y']), axis((0, 0, 1), e['z'])
    return quat_mul(quat_mul(qy, qx), qz)


def ue_quat_to_rotator(q):
    """Unreal FQuat::Rotator(), in degrees - Pitch, Yaw, Roll."""
    x, y, z, w = q
    sing = z * x - w * y
    yaw_y, yaw_x = 2 * (w * z + x * y), 1 - 2 * (y * y + z * z)
    thr = 0.4999995
    yaw = math.degrees(math.atan2(yaw_y, yaw_x))

    def norm(a):
        a = (a + 180) % 360 - 180
        return a
    if sing < -thr:
        pitch, roll = -90.0, norm(-yaw - 2 * math.degrees(math.atan2(x, w)))
    elif sing > thr:
        pitch, roll = 90.0, norm(yaw - 2 * math.degrees(math.atan2(x, w)))
    else:
        pitch = math.degrees(math.asin(2 * sing))
        roll = math.degrees(math.atan2(-2 * (w * x + y * z), 1 - 2 * (x * x + y * y)))
    clean = lambda a: 0.0 if abs(a) < 1e-6 else round(a, 6)
    return {'pitch': clean(pitch), 'yaw': clean(yaw), 'roll': clean(roll)}


def clean_num(v):
    if isinstance(v, float):
        r = round(v, 6)
        return int(r) if r == int(r) and abs(r) < 1e15 else r
    return v


class Converter:
    def __init__(self, unity_root):
        self.root = unity_root
        self.assets = os.path.join(unity_root, 'Assets')
        self.guid_to_path = {}
        for dirpath, _, files in os.walk(self.assets):
            for f in files:
                if f.endswith('.meta'):
                    p = os.path.join(dirpath, f)
                    m = re.search(r'^guid: ([0-9a-f]{32})', open(p, encoding='utf-8', errors='ignore').read(), re.M)
                    if m:
                        self.guid_to_path[m.group(1)] = p[:-5]
        self.id_cache = {}
        self.warnings = []

    def definition_id(self, guid):
        if guid in self.id_cache:
            return self.id_cache[guid]
        path = self.guid_to_path.get(guid)
        result = None
        if path and path.endswith('.asset'):
            for cls, fid, kind, body in load_unity_yaml(path):
                if kind == 'MonoBehaviour' and '_id' in body:
                    result = body['_id']
        self.id_cache[guid] = result
        return result

    def convert_value(self, key, value, context):
        if isinstance(value, dict):
            keys = set(value.keys())
            if 'fileID' in keys:
                if value.get('fileID', 0) == 0:
                    return None
                ref = self.definition_id(value.get('guid', ''))
                if ref is None:
                    self.warnings.append(f'{context}.{key}: reference to a non-definition asset dropped')
                return ref
            if keys == {'x', 'y', 'z'}:
                return {k: clean_num(v) for k, v in unity_to_ue_vec(value).items()}
            if keys == {'x', 'y', 'z', 'w'}:
                return {k: clean_num(v) for k, v in unity_to_ue_quat(value).items()}
            if keys == {'r', 'g', 'b', 'a'}:
                return {k: clean_num(value[k]) for k in ('r', 'g', 'b', 'a')}
            sub = self.struct_name(key, context)
            return {k: v for k, v in ((k, self.convert_value(k, v, sub)) for k, v in value.items()) if v is not None}
        if isinstance(value, list):
            sub = self.struct_name(key, context)
            return [self.convert_value(key, v, sub) for v in value]
        if isinstance(value, int) and not isinstance(value, bool):
            if key in BOOL_FIELDS:
                return bool(value)
            enum = CONTEXT_ENUMS.get((context, key)) or ENUMS.get(key)
            if enum is not None:
                if 0 <= value < len(enum):
                    return enum[value]
                self.warnings.append(f'{context}.{key}: enum value {value} out of range')
            return value
        if value is None:
            return None
        return clean_num(value)

    @staticmethod
    def struct_name(key, context):
        return {'slots': 'HardpointSlot', 'startingFleet': 'StartingUnit', 'sides': 'BattleSide',
                'bodies': 'CelestialBody', 'dropZones': 'DropZone', 'layers': 'EffectLayer',
                'effects': 'Effect', 'sounds': 'Sound', 'entries': context + 'Entry',
                'surfaceSites': 'SurfaceSite'}.get(key, context)

    # ------------------------------------------------------------------ greybox prefabs

    def greybox_from_prefab(self, prefab_path, visual_key):
        docs = load_unity_yaml(prefab_path)
        objects, transforms, meshes = {}, {}, {}
        for cls, fid, kind, body in docs:
            if kind == 'GameObject':
                objects[fid] = body
            elif kind == 'Transform':
                transforms[fid] = body
            elif kind == 'MeshFilter':
                meshes[body['m_GameObject']['fileID']] = body['m_Mesh']

        def local_matrix(t):
            p, q, s = t['m_LocalPosition'], t['m_LocalRotation'], t['m_LocalScale']
            return (p['x'], p['y'], p['z']), (q['x'], q['y'], q['z'], q['w']), (s['x'], s['y'], s['z'])

        def rotate(q, v):
            qv = (v[0], v[1], v[2], 0.0)
            qc = (-q[0], -q[1], -q[2], q[3])
            r = quat_mul(quat_mul(q, qv), qc)
            return r[:3]

        def to_root(tid):
            """Composes local TRS up to the prefab root, no shear in greybox prefabs."""
            t = transforms[tid]
            pos, rot, scl = local_matrix(t)
            father = t['m_Father']['fileID']
            if father == 0:
                return (0.0, 0.0, 0.0), (0.0, 0.0, 0.0, 1.0), (1.0, 1.0, 1.0), True
            ppos, prot, pscl, _ = to_root(father)
            scaled = (pos[0] * pscl[0], pos[1] * pscl[1], pos[2] * pscl[2])
            wpos = tuple(a + b for a, b in zip(ppos, rotate(prot, scaled)))
            return wpos, quat_mul(prot, rot), (scl[0] * pscl[0], scl[1] * pscl[1], scl[2] * pscl[2]), False

        primitives, markers = [], []
        for tid, t in transforms.items():
            go = objects[t['m_GameObject']['fileID']]
            name = go['m_Name']
            pos, rot, scl, is_root = to_root(tid)
            if is_root:
                continue
            ue_pos = unity_to_ue_vec({'x': pos[0], 'y': pos[1], 'z': pos[2]})
            ue_rot = ue_quat_to_rotator(tuple(unity_to_ue_quat({'x': rot[0], 'y': rot[1], 'z': rot[2], 'w': rot[3]}).values()))
            mesh = meshes.get(t['m_GameObject']['fileID'])
            if mesh is not None:
                shape = PRIMITIVES.get(mesh.get('fileID')) if mesh.get('guid') == BUILTIN_GUID else None
                if shape is None:
                    self.warnings.append(f'{visual_key}/{name}: non-primitive mesh skipped')
                    continue
                sx, sy, sz = scl
                if shape == 'Cylinder':
                    sy *= 2.0  # Unity's cylinder is 2 m tall along its local Y. Ours is 1 m along Z
                ue_scale = {'x': sz, 'y': sx, 'z': sy}
                primitives.append({'name': name, 'shape': shape,
                                   'location': {k: clean_num(v) for k, v in ue_pos.items()},
                                   'rotation': ue_rot,
                                   'scale': {k: clean_num(v) for k, v in ue_scale.items()}})
            elif re.match(r'^(HP|ENG|HANGAR|CAM)_', name):
                markers.append({'name': name, 'location': {k: clean_num(v) for k, v in ue_pos.items()},
                                'rotation': ue_rot})
        primitives.sort(key=lambda p: p['name'])
        markers.sort(key=lambda m: m['name'])
        return {'primitives': primitives, 'markers': markers}

    # ------------------------------------------------------------------ definitions

    def convert_asset(self, path):
        for cls, fid, kind, body in load_unity_yaml(path):
            if kind != 'MonoBehaviour':
                continue
            ident = body.get('m_EditorClassIdentifier', '')
            cls_name = ident.split('.')[-1] if ident else ''
            if cls_name not in FOLDERS:
                continue
            type_name, folder = FOLDERS[cls_name]
            out = {'type': type_name}
            for k, v in body.items():
                if not k.startswith('_'):
                    continue
                key = k[1:]
                if key in DROP_FIELDS:
                    continue
                if type_name == 'VisualSet' and key == 'entries':
                    out[key] = [self.convert_visual_entry(e, body.get('_id')) for e in (v or [])]
                    continue
                cv = self.convert_value(key, v, type_name)
                if cv is not None:
                    out[key] = cv
            return folder, out
        return None, None

    def convert_visual_entry(self, entry, set_id):
        result = {'visualKey': entry['visualKey']}
        guid = (entry.get('prefabReference') or {}).get('m_AssetGUID')
        prefab = self.guid_to_path.get(guid) if guid else None
        if prefab and prefab.endswith('.prefab'):
            result['greybox'] = self.greybox_from_prefab(prefab, entry['visualKey'])
        else:
            self.warnings.append(f'{set_id}/{entry["visualKey"]}: prefab not found')
        result['autoFitToLength'] = bool(entry.get('autoFitToLength', 1))
        rc = entry.get('rotationCorrection') or {'x': 0, 'y': 0, 'z': 0}
        result['rotationCorrection'] = ue_quat_to_rotator(
            tuple(unity_to_ue_quat(dict(zip('xyzw', unity_euler_to_quat(rc)))).values()))
        result['offsetCorrection'] = {k: clean_num(v) for k, v in unity_to_ue_vec(entry.get('offsetCorrection') or {'x': 0, 'y': 0, 'z': 0}).items()}
        result['manualScaleMultiplier'] = clean_num(entry.get('manualScaleMultiplier', 1))
        return result


def main():
    unity_root, out_root = sys.argv[1], sys.argv[2]
    conv = Converter(unity_root)
    content = os.path.join(conv.assets, '_Project', 'Content')
    written = 0
    for dirpath, _, files in os.walk(content):
        for f in sorted(files):
            if not f.endswith('.asset'):
                continue
            folder, data = conv.convert_asset(os.path.join(dirpath, f))
            if data is None:
                conv.warnings.append(f'{f}: not a known definition type, skipped')
                continue
            os.makedirs(os.path.join(out_root, folder), exist_ok=True)
            with open(os.path.join(out_root, folder, data['id'] + '.json'), 'w', encoding='utf-8', newline='\n') as fh:
                json.dump(data, fh, indent='\t')
                fh.write('\n')
            written += 1
    for w in conv.warnings:
        print('warning:', w)
    print(f'{written} definitions written to {out_root}')


if __name__ == '__main__':
    main()
