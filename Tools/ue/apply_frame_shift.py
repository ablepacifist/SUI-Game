r"""Align each ship's PHYSICS to its visual model: translate its collision boxes, hangar bay and every
hardpoint by the offset between the data frame, gen_collision/measure subtract the mesh bounds centre, and the
visual frame, BindVisual renders the mesh UNCENTERED. Box shapes are unchanged -- only their position moves
onto the real hull -- so collision behaviour is the same, just where the model actually is. Turret guns are
re-placed afterwards by sync_turret_hardpoints. ONE-SHOT, adds the offset. Do not run twice.

Run headless:  .\Tools\run_editor_python.ps1 Tools\ue\apply_frame_shift.py
"""
import json, math, os, unreal
DATA = r"E:\Unreal\SUIGame\Content\SUI\Data"
PML = unreal.ProceduralMeshLibrary
def load(p):
    with open(p, encoding='utf-8') as f: return json.load(f)
def save(p, d):
    open(p, 'w', encoding='utf-8', newline='\n').write(json.dumps(d, indent='\t') + '\n')

sw = load(os.path.join(DATA, 'visualsets', 'visualset.swhero.json'))
by_key = {e['visualKey']: e for e in sw['entries']}

def shift_of(ship):
    e = by_key.get(ship.get('visualKey', ''))
    if not e or not e.get('mesh'): return None
    mp = e['mesh'].split('.')[0]
    if not unreal.EditorAssetLibrary.does_asset_exist(mp): return None
    sm = unreal.load_asset(mp)
    yaw = math.radians(float(e.get('rotationCorrection', {}).get('yaw', 0.0)))
    c, sn = math.cos(yaw), math.sin(yaw)
    try: nsec = sm.get_num_sections(0)
    except Exception: nsec = len(sm.get_editor_property('static_materials'))
    mn = [1e18, 1e18, 1e18]; mx = [-1e18, -1e18, -1e18]
    for si in range(nsec):
        try: verts, _t, _n, _u, _tg = PML.get_section_from_static_mesh(sm, 0, si)
        except Exception: continue
        for v in verts:
            p = (v.x * c - v.y * sn, v.x * sn + v.y * c, v.z)
            for k in range(3):
                if p[k] < mn[k]: mn[k] = p[k]
                if p[k] > mx[k]: mx[k] = p[k]
    if mx[0] <= mn[0]: return None
    manual = float(e.get('manualScaleMultiplier', 1) or 1)
    scale = (float(ship['lengthMeters']) / (mx[0] - mn[0])) * manual
    return [(mn[k] + mx[k]) * 0.5 * scale for k in range(3)]

done = []
for fn in sorted(os.listdir(os.path.join(DATA, 'ships'))):
    if not fn.endswith('.json'): continue
    sp = os.path.join(DATA, 'ships', fn)
    s = load(sp)
    if not s.get('collisionBoxes'): continue
    sh = shift_of(s)
    if sh is None: continue
    for b in s['collisionBoxes']:
        b['center']['x'] = round(b['center']['x'] + sh[0], 2)
        b['center']['y'] = round(b['center']['y'] + sh[1], 2)
        b['center']['z'] = round(b['center']['z'] + sh[2], 2)
    if 'hangarBay' in s:
        hb = s['hangarBay']['center']
        hb['x'] = round(hb['x'] + sh[0], 2); hb['y'] = round(hb['y'] + sh[1], 2); hb['z'] = round(hb['z'] + sh[2], 2)
    save(sp, s)
    # shift every hardpoint in this ship's layout - turret guns are re-synced afterwards. This keeps the rest on-model
    lid = s.get('hardpointLayout', '')
    lp = os.path.join(DATA, 'layouts', lid + '.json')
    if lid and os.path.exists(lp):
        lay = load(lp); L = float(s['lengthMeters'])
        for slot in lay.get('slots', []):
            np = slot.get('normalizedPosition')
            if np:
                np['x'] = round(np['x'] + sh[0] / L, 6); np['y'] = round(np['y'] + sh[1] / L, 6); np['z'] = round(np['z'] + sh[2] / L, 6)
        save(lp, lay)
    done.append((s['id'], sh))
    unreal.log('SUI_APPLY %-26s shifted +(%.1f, %.1f, %.1f)' % (s['id'], sh[0], sh[1], sh[2]))
unreal.log('SUI_APPLY done (%d ships)' % len(done))
