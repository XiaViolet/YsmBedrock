"""Check the body/hand boundary and texture-coordinate conversion."""
import json
import os
import pathlib
import subprocess
import tempfile
import unittest
import zipfile

from test_import import EXE, SAMPLE


class ClientGeometryTests(unittest.TestCase):
    def test_captured_wine_fox_world_and_paper_doll_share_the_actor_pixel_basis(self):
        source = pathlib.Path(__file__).parent / 'fixtures/wine_fox_hand_stack_26_60_05.json'
        traces = json.loads(source.read_text())
        cases = [traces['world_torch'], traces['inventory_stairs']]
        world, doll = json.loads(subprocess.check_output([EXE, '--hand-slot-bindings', json.dumps(cases)]))
        for i, expected in enumerate(cases[1]['mesh_root']):
            self.assertAlmostEqual(doll['root'][i], expected, delta=.001)
        # The UI caller already bound rightitem to the YSM locator. Retargeting must not apply it twice.
        self.assertEqual(doll['item'], cases[1]['entry'])
        # Measured native torch centre in wrist pixels. The 0.7-scale wine fox wrist replaces
        # the unit Steve wrist; the item must preserve this local point through the actor rotation.
        def point(matrix, xyz):
            return [sum(matrix[4*c+r]*v for c,v in enumerate([*xyz,1])) for r in range(3)]
        expected = point(world['root'], point(cases[0]['target'], [5,3,-3]))
        for actual, wanted in zip(world['item'][12:15], expected):
            self.assertAlmostEqual(actual, wanted, places=4)

    def test_default_item_renderer_uses_tool_mace_and_cube_display(self):
        identity = [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1]
        ids = ['minecraft:diamond_sword', 'minecraft:mace', 'minecraft:stone',
               'minecraft:saddle', 'minecraft:stick', 'minecraft:trident', 'other:diamond_sword', 'minecraft:wooden_spear']
        cases = [dict(target=identity, ordinary=name, block=name == 'minecraft:stone', hand_equipped=name.endswith('_sword')) for name in ids]
        poses = json.loads(subprocess.check_output([str(EXE), '--hand-slot-bindings', json.dumps(cases)]))
        self.assertEqual(poses[5:], [None]*3)
        for pose, centre, expected, length in zip(poses, ((8,.5,8),(8,.5,8),(0,0,0),(8,.5,8),(8,.5,8)),
                ((0,.5,-5.6),(0,0,-5.6),(0,1,-4.1),(0,0,-4.6),(0,.5,-5.6)), (.85,1,6,.55,.85)):
            for axis in range(3):
                actual = sum(pose[4*c+axis]*v for c,v in enumerate([*centre,1]))
                self.assertAlmostEqual(actual, expected[axis], places=4)
            self.assertAlmostEqual(sum(pose[i]**2 for i in range(3))**.5, length, places=4)

    def test_ranged_texels_land_at_java_display_coordinates(self):
        identity = [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1]
        # Native texel centre, one texel right, and one texel up, measured
        # from the voxel vertices. Pulling changes the bow mesh offset.
        samples = [
            (False, [0,-5,-3], [90,0,-49], [0,0,0],
             [[-.7892,-16.2861,-2.5],[-.1331,-17.0408,-2.5],[-.0345,-15.6300,-2.5]],
             [[-2,4,-1.7],[-2.45,3.2206,-1.7],[-2.7794,4.45,-1.7]]),
            (True, [2.01,1,-1], [0,-135,90], [6,0,6],
             [[1.51,-1.8284,-1],[1.51,-2.5355,-.2929],[1.51,-1.1213,-.2929]],
             [[1,-1.5,.4],[1.1197,-2.1876,-.1682],[1.1005,-.92,-.2808]]),
        ]
        cases = [dict(target=identity, bow=bow, sprite=dict(position=p, rotation=r, pivot=v,
                      scale=[1,1,1], dimensions=[16,16])) for bow,p,r,v,_,_ in samples]
        poses = json.loads(subprocess.check_output([str(EXE), '--hand-slot-bindings', json.dumps(cases)]))
        for pose, (_,_,_,_,native,java) in zip(poses, samples):
            for pos, expected in zip(native, java):
                for axis in range(3):
                    result = sum(pose[4*c+axis]*v for c,v in enumerate([*pos,1]))
                    self.assertAlmostEqual(result, expected[axis], places=3)

    def test_trident_tips_match_java_held_and_throwing_transforms(self):
        identity = [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1]
        cases = [dict(target=identity, trident=using, left=left)
                 for left in (False, True) for using in (False, True)]
        poses = json.loads(subprocess.check_output([str(EXE), '--hand-slot-bindings', json.dumps(cases)]))
        # Java 1.21.1 builtin renderer. Positions in locator pixels after
        # the YSM hand layer; each pair is the central tine and the tail.
        for pose, (tip, tail) in zip(poses, (
            ((-.071797, .071797, -14.6), (-.071797, .071797, 16.4)),
            ((0, 0, 11.4), (0, 0, -19.6)),
            ((.071797, -.071797, -14.6), (.071797, -.071797, 16.4)),
            ((0, 0, 11.4), (0, 0, -19.6)),
        )):
            for y, wanted in ((-4, tip), (27, tail)):
                for axis in range(3):
                    self.assertAlmostEqual(pose[12 + axis] + y * pose[4 + axis], wanted[axis], places=4)

    def test_spyglass_parent_cancels_native_held_and_scoped_root(self):
        grip = [1,0,0,0, 0,1,0,0, 0,0,1,0, 2,3,4,1]
        # Captured after native setup, in bone-local space, for held and raised.
        positions = ([1,-2,0], [-1,3,-3])
        cases = [dict(target=grip, spyglass_channels=dict(position=p, rotation=[0,-90,0], scale=s))
                 for p,s in [(positions[0],[1,1,1]), (positions[1],[1,1,1]), (positions[1],[0,0,0])]]
        held, scoped, hidden = json.loads(subprocess.check_output([str(EXE),'--hand-slot-bindings',json.dumps(cases)]))
        self.assertIsNone(hidden)
        for parent, (px,py,pz) in zip((held,scoped), positions):
            # Transform the centres of the glass and eyepiece through the
            # native animated root, then check their Java locator positions.
            for x, java_z in [(-11.1,-5.1),(0,6)]:
                native = [px-1,-py-1,pz+x,1]
                point = [sum(parent[4*c+r]*native[c] for c in range(4)) for r in range(3)]
                for actual, expected in zip(point, (2,4,4+java_z)):
                    self.assertAlmostEqual(actual, expected, places=4)

    def test_slot_expression_follows_hand_and_preserves_child_animation(self):
        # Column-major, as supplied by the Bedrock renderer. The new grip
        # turns 90 degrees around Z. The item has a two-unit local X offset.
        identity = [1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1]
        def translated(x):
            return identity[:12] + [x,0,0,1]
        target = [0,1,0,0, -1,0,0,0, 0,0,1,0, 4,5,0,1]
        expected = target[:12] + [4,7,0,1]
        base = dict(binding='q.item_slot_to_bone_name(c.item_slot)', old_parent=translated(10),
                    child=translated(12), target=target)
        cases = [base, dict(base, identity=True), dict(base, same=True),
                 dict(base, old_parent=[0]*16), dict(base, binding="'head'"),
                 dict(base, binding='query.item_slot_to_bone_name( context.item_slot );'),
                 dict(base, binding="q.item_slot_to_bone_name(c.item_slot) + 1"),
                 dict(base, child=[0]*16, old_parent=[0]*16, same=True, vanilla_charge=True,
                      local=dict(position=[2,-1,0], rotation=[0,0,90], scale=[1,2,1]))]
        result = subprocess.check_output([str(EXE), '--hand-slot-bindings', json.dumps(cases)])
        self.assertEqual(json.loads(result),
                         [expected, target, translated(12), translated(12), None, expected, None,
                          [0,1,0,0, -2,0,0,0, 0,0,1,0, 3,7,0,1]])

    def test_slot_root_rotation_matches_recorded_engine_basis(self):
        path = pathlib.Path(__file__).parent / 'fixtures/native_bone_basis_26_60_05.json'
        recorded = json.loads(path.read_text())['cases']
        cases, expected = [], []
        for key, angles in [('rotation_xyz', [30,40,50]), ('rotation_z', [0,0,50])]:
            for charge in [False, True]:
                cases.append(dict(binding='q.item_slot_to_bone_name(c.item_slot)', child=[0]*16,
                                  target=recorded['neutral'], vanilla_charge=charge,
                                  local=dict(rotation=angles, scale=[1]*3, position=[0]*3)))
                expected.append(recorded['neutral' if charge and key == 'rotation_z' else key])
        result = json.loads(subprocess.check_output([str(EXE), '--hand-slot-bindings', json.dumps(cases)]))
        for actual, reference in zip(result, expected):
            for v, ref in zip(actual, reference):
                self.assertAlmostEqual(v, ref, places=6)

    def test_local_hand_replay_accepts_more_than_64_roaming_fields(self):
        script = ''.join(f'v.roaming.f{i}=1;' for i in range(65))
        with tempfile.TemporaryDirectory() as directory:
            pack = self.fixture(directory, [{'name':'RightArm'}],
                                animations={'main': {'idle': {'timeline': {'0': script}}}})
            report = json.loads(subprocess.check_output(
                [str(EXE), '--hand-animations', str(pack), json.dumps({'frames':[{'time':0}]})]))
            self.assertEqual(report['expression_failures'], 0)
            self.assertEqual(len(report['frames']), 1)

    def inspect(self, path=SAMPLE, command='--client-geometry'):
        result = subprocess.run([str(EXE), command, str(path)], capture_output=True, encoding='utf-8')
        self.assertEqual(result.returncode, 0, result.stderr)
        return json.loads(result.stdout)

    def test_body_and_first_person_bones_have_separate_names_and_parents(self):
        report = self.inspect()
        bones = report['geometry']['minecraft:geometry'][0]['bones']
        names = {bone['name'] for bone in bones}
        surface, = report['one_sided_parts']
        parent = next(b['parent'] for b in bones if b['name'] == surface)
        self.assertEqual(report['body_bones'][parent], 'Skirt_Front_white')
        anchors = {'__ysm_equipment_rightitem', '__ysm_equipment_leftitem', '__ysm_camera_head', '__ysm_world_head'}
        self.assertTrue(anchors <= names)
        self.assertEqual(len(names - anchors), 193)
        self.assertEqual(len(names), len(bones))
        self.assertEqual(len(report['body_bones']), 178)
        self.assertEqual(len(report['arm_bones']), 6)
        self.assertEqual(set(report['arm_carriers']), {'leftarm', 'rightarm'})
        for bone in bones:
            if 'parent' in bone:
                self.assertIn(bone['parent'], names)
        self.assertEqual(sum(len(bone.get('cubes', [])) for bone in bones), 1524)
        self.assertFalse(set(report['body_bones']) & set(report['arm_bones']))

    def test_addons_can_address_native_shoulders_and_wrists_independently_of_world_grips(self):
        report = self.inspect()
        bones = {bone['name']: bone for bone in report['geometry']['minecraft:geometry'][0]['bones']}
        self.assertEqual(report['first_person_items'], {'rightitem': 'rightitem', 'leftitem': 'leftitem'})
        self.assertNotIn('parent', bones['root'])
        self.assertEqual(bones['waist']['parent'], 'root')
        self.assertEqual(bones['body']['parent'], 'waist')
        for side, x in [('right', -1), ('left', 1)]:
            arm, item = side + 'arm', side + 'item'
            self.assertEqual(bones[arm]['parent'], 'body')
            self.assertEqual(bones[arm]['pivot'], [5 * x, 22, 0])
            self.assertEqual(bones[item]['parent'], arm)
            self.assertEqual(bones[item]['pivot'], [6 * x, 15, 1])
            self.assertNotIn(item, report['body_bones'])
            self.assertEqual(report['body_bones']['__ysm_world_' + item], report['item_locators'][item])

    def test_first_person_uvs_keep_the_original_normalized_coordinates(self):
        report = self.inspect()
        with zipfile.ZipFile(SAMPLE) as archive:
            original = json.loads(archive.read('Sahngshan_huiliyi/models/arm.json'))['minecraft:geometry'][0]
        source = {bone['name']: bone for bone in original['bones']}
        native = {bone['name']: bone for bone in report['geometry']['minecraft:geometry'][0]['bones']}
        for name, logical in report['arm_bones'].items():
            for before, after in zip(source[logical]['cubes'], native[name]['cubes']):
                for face, uv in before['uv'].items():
                    for key in ['uv', 'uv_size']:
                        self.assertEqual(after['uv'][face][key], [value * 2 for value in uv[key]])
        right = next(native[name] for name, logical in report['arm_bones'].items() if logical == 'RightArm')
        self.assertEqual(right['pivot'], [-5, 22, 0])

    def fixture(self, directory, arm_bones, animations=None, body_bones=None):
        directory = pathlib.Path(directory)
        geometry = lambda bones, size: {'format_version': '1.12.0', 'minecraft:geometry': [
            {'description': {'identifier': 'geometry.test', 'texture_width': size, 'texture_height': size}, 'bones': bones}]}
        files = {'main.json': geometry(body_bones or [{'name': 'root', 'pivot': [0, 0, 0]}], 256),
                 'arm.json': geometry(arm_bones, 128)}
        sets = animations or {'main': {'idle': {}}}
        manifest = {'spec': 2, 'files': {'player': {'model': {'main': 'main.json', 'arm': 'arm.json'},
                     'texture': ['texture.png'], 'animation': {key: key + '.animation.json' for key in sets}}}}
        files['ysm.json'] = manifest
        for key, clips in sets.items():
            files[key + '.animation.json'] = {'animations': clips}
        for name, value in files.items():
            (directory / name).write_text(json.dumps(value), encoding='utf-8')
        with zipfile.ZipFile(SAMPLE) as archive:
            (directory / 'texture.png').write_bytes(archive.read('Sahngshan_huiliyi/textures/default.png'))
        return directory

    def test_boundary_point_faces_select_the_edge_texel_and_keep_authored_rectangles(self):
        faces = {'south': {'uv': [256, 0], 'uv_size': [0, 0]},
                 'north': {'uv': [161, 50], 'uv_size': [45, 45]},
                 'east': {'uv': [14, 15], 'uv_size': [0, 0]},
                 'west': {'uv': [256, 0], 'uv_size': [-2, 4]}}
        bones = [{'name': 'Magic', 'cubes': [{'origin': [0, 0, 0], 'size': [1, 1, 0], 'uv': faces}]}]
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [], body_bones=bones)
            png = (path / 'texture.png').read_bytes()
            width, height = (int.from_bytes(png[n:n+4], 'big') for n in (16, 20))
            native = self.inspect(path)['geometry']['minecraft:geometry'][0]['bones']
            cube = next(b for b in native if b.get('cubes'))['cubes'][0]
            self.assertEqual(cube['uv'], {**faces, 'south': {'uv': [256-128/width, 128/height], 'uv_size': [0, 0]}})

    @unittest.skipUnless(os.environ.get('YSM_TEST_KIPFEL_PACKED'), 'requires the original Kipfel .ysm')
    def test_packed_player_shells_keep_their_body_and_arm_owners(self):
        report = self.inspect(os.environ['YSM_TEST_KIPFEL_PACKED'])
        bones = {bone['name']: bone for bone in report['geometry']['minecraft:geometry'][0]['bones']}
        expected = {'cat': 10, 'leftfish': 3, 'rightfish': 3, 'LeftLeg': 3, 'Leftfinger2': 2,
                    'Rightfinger2': 2, 'eyemask': 1, 'smoke': 1, 'Leftfinger': 1, 'Rightfinger': 1}
        actual = {}
        self.assertEqual(len(report['one_sided_parts']), len(expected))
        for part in report['one_sided_parts']:
            owner = report['opacity_parts'].get(part, part)
            if owner in report['arm_bones']:
                self.assertEqual(report['arm_parts'][part], report['arm_parts'][owner])
                continue
            name = report['body_bones'][owner]
            mesh = bones[part]['poly_mesh']
            count, remainder = divmod(len(mesh['polys']), 6)
            self.assertEqual(remainder, 0)
            actual[name] = actual.get(name, 0) + count
        self.assertEqual(actual, expected)

    @unittest.skipUnless(os.environ.get('YSM_TEST_KIPFEL_PACKED'), 'requires the original Kipfel .ysm')
    def test_packed_player_only_insets_zero_width_or_height_at_the_texture_edge(self):
        report = self.inspect(os.environ['YSM_TEST_KIPFEL_PACKED'])
        meshes = [bone['poly_mesh'] for bone in report['geometry']['minecraft:geometry'][0]['bones']
                  if 'poly_mesh' in bone]
        inset = 0
        ordinary_boundary = 0
        for mesh in meshes:
            self.assertTrue(mesh['normalized_uvs'])
            for face in mesh['polys']:
                for axis in (0, 1):
                    coords = {mesh['uvs'][corner[2]][axis] for corner in face}
                    if coords & {0, 1}:
                        self.assertGreater(len(coords), 1)
                        ordinary_boundary += 1
                    if coords in ({0.5 / 512}, {1 - 0.5 / 512}):
                        inset += 1
        self.assertEqual((inset, ordinary_boundary), (148, 275))

    def test_player_and_projectile_split_only_closed_cubes_with_signed_extent(self):
        faces = {key: {'uv': [0, 0], 'uv_size': [1, 1]} for key in ('east', 'west', 'north', 'south', 'up', 'down')}
        def cube(size, uv=faces, **settings):
            return {'origin': [1, 2, 3], 'size': size, 'uv': uv, **settings}
        normal = [cube([2, 3, 4]), cube([0, -3, 4]),
                  cube([-2, 3, 4], {'north': faces['north']})]
        signed_cubes = [cube([-2, 3, 4]), cube([-2, -3, 4]), cube([-2, -3, -4]), cube([1, 3, 4], inflate=-1)]
        with tempfile.TemporaryDirectory() as directory:
            bones = [{'name': 'Mixed', 'pivot': [1, 2, 3], 'mirror': True, 'cubes': normal + signed_cubes},
                     {'name': 'Negative', 'parent': 'Mixed', 'cubes': [cube([-2, -3, -4], [0, 0])]}]
            path = self.fixture(directory, [], body_bones=bones)
            descriptor = json.loads((path / 'ysm.json').read_text())
            descriptor['properties'] = {'all_cutout': True}
            descriptor['files']['projectiles'] = {'minecraft:trident': {
                'model': 'main.json', 'texture': 'texture.png'}}
            (path / 'ysm.json').write_text(json.dumps(descriptor))
            target = subprocess.check_output([str(EXE), '--target-client-geometry', str(path),
                json.dumps({'kind': 'projectile', 'entity_type': 'minecraft:trident'})], encoding='utf-8')
            for report in (self.inspect(path), json.loads(target)):
                native = {b['name']: b for b in report['geometry']['minecraft:geometry'][0]['bones']}
                names = {v: k for k, v in report['body_bones'].items()}
                self.assertEqual(native[names['Mixed']]['cubes'], normal)
                part, = set(report['one_sided_parts']) - {names['Negative']}
                self.assertIn(names['Negative'], report['one_sided_parts'])
                self.assertEqual(native[part]['cubes'], signed_cubes)
                self.assertTrue(native[part]['mirror'])
                self.assertEqual(native[part]['parent'], names['Mixed'])
                self.assertEqual(native[part]['pivot'], [1, 2, 3])
                self.assertEqual(report['opacity_parts'][part], names['Mixed'])

    def test_all_cutout_keeps_ordinary_preview_cubes_two_sided(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [], body_bones=[
                {'name': 'ordinary', 'cubes': [{'origin': [0, 0, 0], 'size': [2, 3, 4], 'uv': [8, 8]}]},
                {'name': 'signed', 'cubes': [{'origin': [6, 0, 0], 'size': [-2, 3, 4], 'uv': [8, 8]}]}])
            descriptor = json.loads((path / 'ysm.json').read_text())
            args = [EXE, '--preview-mesh', path, json.dumps({'clip': 'idle', 'times': [0]})]
            ordinary, = json.loads(subprocess.check_output(args))
            descriptor['properties'] = {'all_cutout': True}
            (path / 'ysm.json').write_text(json.dumps(descriptor))
            cutout, = json.loads(subprocess.check_output(args))
        self.assertTrue(cutout['valid'])
        self.assertGreater(cutout['vertices'], 36)
        self.assertLess(cutout['vertices'], 72)
        self.assertEqual(cutout, ordinary)

    def test_first_person_polygon_positions_follow_arm_pivot_and_preserve_uvs(self):
        for normalized in (False, True):
            with self.subTest(normalized=normalized), tempfile.TemporaryDirectory() as directory:
                mesh = {'positions': [[-10, 10, 1], [-6, 10, 1], [-6, 14, 1], [-10, 14, 1]],
                        'normals': [[0, 0, 1]], 'uvs': [[0.25, 0.5]] * 4,
                        'polys': [[[i, 0, i] for i in range(4)]], 'normalized_uvs': normalized}
                path = self.fixture(directory, [{'name': 'RightArm', 'pivot': [-10, 10, 1], 'poly_mesh': mesh}])
                report = self.inspect(path)
                bones = report['geometry']['minecraft:geometry'][0]['bones']
                arm = next(bone for bone in bones if report['arm_bones'].get(bone['name']) == 'RightArm')
                self.assertEqual(arm['pivot'], [-5, 22, 0])
                self.assertEqual(arm['poly_mesh']['positions'], [[-5, 22, 0], [-1, 22, 0], [-1, 26, 0], [-5, 26, 0]])
                self.assertEqual(arm['poly_mesh']['normals'], mesh['normals'])
                self.assertEqual(arm['poly_mesh']['polys'], mesh['polys'])
                self.assertEqual(arm['poly_mesh']['uvs'], mesh['uvs'] if normalized else [[0.5, 1]] * 4)

    def test_held_items_use_source_hand_locators_and_preserve_their_parent_and_pivot(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [], body_bones=[
                {'name': 'root', 'pivot': [0, 0, 0]},
                {'name': 'RightHandLocator1', 'parent': 'root', 'pivot': [-4, 16, 1]},
                {'name': 'RightHandLocator', 'parent': 'root', 'pivot': [-3, 15, 2]},
                {'name': 'LeftHandLocator', 'parent': 'root', 'pivot': [3, 15, 2]},
                {'name': 'LeftHandLocators', 'parent': 'root', 'pivot': [0, 0, 0]}])
            report = self.inspect(path)
        self.assertEqual(report['item_locators'], {'rightitem': 'RightHandLocator', 'leftitem': 'LeftHandLocator'})
        native = {bone['name']: bone for bone in report['geometry']['minecraft:geometry'][0]['bones']}
        root = next(name for name, logical in report['body_bones'].items() if logical == 'root')
        self.assertEqual(native['__ysm_world_rightitem']['parent'], root)
        self.assertEqual(native['__ysm_world_rightitem']['pivot'], [-3, 15, 2])
        self.assertEqual(native['__ysm_world_leftitem']['pivot'], [3, 15, 2])
        self.assertEqual(len(report['body_bones']), 6)

    def test_numbered_grips_fill_free_slots_after_reserving_the_legacy_bits(self):
        def locator(name):
            return {'name': name, 'parent': 'root', 'pivot': [0, 15, 0]}
        with tempfile.TemporaryDirectory() as directory:
            bones = [{'name': 'root'}]
            bones.extend(locator('RightHandLocator' + suffix) for suffix in ('', '1', '2', '4', '8', '9', '17'))
            bones.extend(locator('LeftHandLocator' + suffix) for suffix in ('0', '1', '2', '3'))
            report = self.inspect(self.fixture(directory, [], body_bones=bones))
        self.assertEqual(report['hand_draw_masks'], [191, 15])
        self.assertEqual(report['item_locators'], {'rightitem': 'RightHandLocator', 'leftitem': 'LeftHandLocator0'})
        self.assertEqual(report['body_bones']['__ysm_leftitem4'], 'LeftHandLocator1')
        for suffix in ('2', '4', '8'):
            self.assertEqual(report['body_bones']['__ysm_rightitem' + suffix], 'RightHandLocator' + suffix)

    def test_bundled_fox_hand_masks_across_authored_weapon_and_form_changes(self):
        assets = pathlib.Path(__file__).resolve().parents[1] / 'assets'
        def masks(pack, frames):
            result = json.loads(subprocess.check_output([EXE, '--player-animations', pack, json.dumps(dict(frames=frames))]))
            self.assertEqual(result['expression_failures'], 0)
            rows = []
            for frame in result['frames']:
                scales = {bone: p['scale'] for bone, p in frame['pose'].items() if p['scale'] != [1, 1, 1]}
                rows.append(json.loads(subprocess.check_output([EXE, '--hand-masks', pack, json.dumps(scales)])))
            return rows
        magic = assets / 'ysm-magical-wine-fox.zip'
        frames = [dict(time=i + t, items=[dict(id='minecraft:'+item, category=category)])
                  for i, (item, category) in enumerate([('diamond_sword','sword'), ('bow','bow'), ('torch','block')])
                  for t in (0, .4)]
        self.assertEqual([row[0] for row in masks(magic, frames)[1::2]], [0, 0, 1])
        wine = assets / 'ysm-wine-fox.zip'
        self.assertTrue({'fox1','fox2','main1','main2'} <= set(self.inspect(wine)['arm_bones'].values()))
        frames = [dict(time=t, extra='extra0', extra_time=t) for t in (0, .4, 1.22, 1.3, 1.55)]
        self.assertEqual(masks(wine, frames), [[1,1], [1,1], [2,2], [2,2], [2,2]])

    def test_hidden_primary_and_numbered_locators_are_independent_in_the_render_pose(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [{'name': 'LeftArm', 'pivot': [5,22,0]}], body_bones=[
                {'name': 'root'}, {'name': 'grip', 'parent': 'root'},
                {'name': 'RightHandLocator', 'parent': 'grip'},
                {'name': 'RightHandLocator3', 'parent': 'root'}])
            for scales, expected in [({}, 5), ({'grip': [0,0,0]}, 4),
                                     ({'RightHandLocator3': [0,0,0]}, 1), ({'root': [0,0,0]}, 0),
                                     ({'grip': [-1,0,1]}, 4), ({'grip': [-1,1,1]}, 5)]:
                out = subprocess.check_output([str(EXE), '--hand-masks', str(path), json.dumps(scales)])
                self.assertEqual(json.loads(out), [expected, 0])
            passes = [{'inventory': False, 'draw': True},
                      {'inventory': False, 'scales': {'grip': [0,0,0]}},
                      {'inventory': True, 'scales': {}},
                      {'inventory': False, 'ui_context': True, 'remote': True, 'draw': True},
                      {'inventory': False, 'ui_context': True, 'draw': True},
                      {'inventory': True, 'scales': {'root': [0,0,0]}},
                      {'inventory': False, 'scales': {}}]
            samples = subprocess.check_output([str(EXE), '--hand-masks', str(path), json.dumps(passes)])
            self.assertEqual(json.loads(samples), [[1,0], [4,1], [4,5], [4,0], [5,0], [4,0], [5,0]])
            geometry = self.inspect(path)
            bones = {b['name']: b for b in geometry['geometry']['minecraft:geometry'][0]['bones']}
            self.assertEqual(bones['leftitem']['parent'], 'leftarm')
            self.assertEqual(bones['leftitem']['pivot'], [6, 15, 1])
            self.assertNotIn('__ysm_world_leftitem', bones)

    def test_same_arm_grips_are_suppressed_while_the_primary_arm_is_visible(self):
        bones = [{'name': 'body'},
                 {'name': 'RightForeArm4', 'parent': 'body'},
                 {'name': 'RightHand', 'parent': 'RightForeArm4'},
                 {'name': 'RightArm2', 'parent': 'RightForeArm4'},
                 {'name': 'RightArm3', 'parent': 'body'},
                 {'name': 'RightHandLocator', 'parent': 'RightHand'},
                 {'name': 'RightHandLocator2', 'parent': 'RightArm2'},
                 {'name': 'RightHandLocator3', 'parent': 'RightArm3'},
                 {'name': 'RightHandLocator4', 'parent': 'body'},
                 {'name': 'LeftHand4', 'parent': 'body'}]
        bones.extend({'name': f'RightHandLocator{i}', 'parent': 'RightForeArm4'} for i in (5, 6, 7, 8))
        bones.extend({'name': f'LeftHandLocator{i}', 'parent': 'LeftHand4'} for i in ('', 2, 3, 8))
        clips = {group: {'authored_' + group: {'bones': {name: {'rotation': [0, 0, 0]}}}}
                 for group, name in [('extra', 'RightHandLocator5'), ('tac', 'RightHandLocator6'),
                                     ('arm', 'RightHandLocator7'), ('main', 'RightHandLocator8'),
                                     ('fp_arm', 'LeftHandLocator3')]}
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [], clips, bones)
            report = self.inspect(path)
            self.assertEqual(report['hand_draw_masks'], [255, 135])
            self.assertEqual(report['redundant_hand_copies'], [2, 130])
            merged = self.inspect(path, '--animation-sets')['body']['animations']
            self.assertIn('RightHandLocator2', merged['hold_mainhand$minecraft:mace']['bones'])
            for scales, masks in [({}, [253, 5]),
                                  ({'RightHandLocator': [0, 0, 0]}, [252, 5]),
                                  ({'RightHand': [0, 0, 0], 'LeftHandLocator': [1, 0, 1]}, [254, 4]),
                                  ({'RightHand': [0, 0, 0], 'RightArm2': [0, 0, 0]}, [252, 5]),
                                  ({'RightForeArm4': [0, 0, 0]}, [12, 5]),
                                  ({'body': [0, 0, 0]}, [0, 0])]:
                with self.subTest(scales=scales):
                    out = subprocess.check_output([EXE, '--hand-masks', path, json.dumps(scales)])
                    self.assertEqual(json.loads(out), masks)

    def test_same_arm_copy_falls_back_for_a_hidden_parent_only(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [], body_bones=[
                {'name': 'RightArm'},
                {'name': 'RightForeArm1', 'parent': 'RightArm'},
                {'name': 'RightForeArm2', 'parent': 'RightArm'},
                {'name': 'RightHandLocator', 'parent': 'RightForeArm1'},
                {'name': 'RightHandLocator2', 'parent': 'RightForeArm2'}])
            for bone, expected in [('RightHandLocator', 0), ('RightForeArm1', 2)]:
                with self.subTest(bone=bone):
                    scales = {bone: [0] * 3, 'RightForeArm2': [1] * 3}
                    out = subprocess.check_output([EXE, '--hand-masks', path, json.dumps(scales)])
                    self.assertEqual(json.loads(out), [expected, 0])

    def test_numbered_grips_without_an_authored_primary_are_preserved(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [], body_bones=[
                {'name': 'RightArm'},
                {'name': 'RightHandLocator1', 'parent': 'RightArm'},
                {'name': 'RightHandLocator2', 'parent': 'RightArm'}])
            self.assertEqual(self.inspect(path)['redundant_hand_copies'], [0, 0])
            out = subprocess.check_output([EXE, '--hand-masks', path, '{}'])
            self.assertEqual(json.loads(out), [3, 0])

    @unittest.skipUnless(os.environ.get('YSM_TEST_ACHERON_PACKED'), 'requires the original Acheron .ysm')
    def test_packed_acheron_has_one_right_grip_during_form_changes(self):
        path = os.environ['YSM_TEST_ACHERON_PACKED']
        geometry = self.inspect(path)
        self.assertEqual(geometry['hand_draw_masks'], [3, 1])
        self.assertEqual(geometry['redundant_hand_copies'], [2, 0])
        for hidden, expected in [({}, [1, 1]), ({'RightHandLocator': [0] * 3}, [0, 1]),
                                 ({'RightHand': [0] * 3}, [2, 1])]:
            with self.subTest(hidden=hidden):
                scales = {'RightForeArm2': [1] * 3, **hidden}
                out = subprocess.check_output([EXE, '--hand-masks', path, json.dumps(scales)])
                self.assertEqual(json.loads(out), expected)
        frames = [dict(time=i, variables={'v.roaming.hq': form},
                       items=[{'id': 'minecraft:stick', 'category': 'none'}])
                  for i, form in enumerate((0, 1, 0))]
        sword = [{'id': 'minecraft:diamond_sword', 'category': 'sword'}]
        frames.extend(dict(time=time, variables={'v.roaming.hq': 1}, items=sword,
                           swinging_hand=hand, swing_progress=progress)
                      for time, hand, progress in [(3.0, -1, 0), (3.25, 0, 0), (3.35, 0, 0.35)])
        replay = json.loads(subprocess.check_output([EXE, '--player-animations', path, json.dumps(dict(frames=frames))]))
        self.assertEqual(replay['expression_failures'], 0)
        self.assertEqual(len(replay['frames']), len(frames))
        for frame, form, expected in zip(replay['frames'], (0, 1, 0, 1, 1, 1), (1, 1, 1, 0, 0, 0)):
            scales = {bone: channels['scale'] for bone, channels in frame['pose'].items()
                      if channels['scale'] != [1, 1, 1]}
            self.assertEqual(frame['pose']['RightForeArm2']['scale'], [form] * 3)
            if expected == 0:
                self.assertEqual(scales['RightHandLocator'], [0] * 3)
                self.assertNotIn('RightHand', scales)
            out = subprocess.check_output([EXE, '--hand-masks', path, json.dumps(scales)])
            self.assertEqual(json.loads(out), [expected, 1])

    def test_numbered_grip_keeps_its_transform_when_its_own_faces_turn_transparent(self):
        clips = {'main': {'idle': {'bones': {'root': {
            'position': ["ysm.bone_transparency('RightHandLocator2',0)", 0, 0]}}}}}
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [], clips, [
                {'name': 'root'}, {'name': 'RightHandLocator', 'parent': 'root'},
                {'name': 'RightHandLocator2', 'parent': 'root',
                 'cubes': [{'origin': [0,0,0], 'size': [1,1,1], 'uv': [0,0]}]}])
            report = self.inspect(path)
        native = {b['name']: b for b in report['geometry']['minecraft:geometry'][0]['bones']}
        grip = '__ysm_rightitem2'
        leaf, = [part for part, owner in report['opacity_parts'].items() if owner == grip]
        self.assertNotEqual(leaf, grip)
        self.assertEqual(native[leaf]['parent'], grip)
        self.assertNotIn('cubes', native[grip])

    def test_native_spear_can_drive_multiple_body_outfits_without_a_first_person_arm(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [], body_bones=[
                {'name': 'root', 'pivot': [0, 0, 0]},
                {'name': 'RightArm', 'parent': 'root', 'pivot': [-5, 22, 0]},
                {'name': 'RightArm3', 'parent': 'root', 'pivot': [-6, 21, 0]},
                {'name': 'RightArm4', 'parent': 'RightArm', 'pivot': [-5, 22, 0]},
                {'name': 'RightArmClothes', 'parent': 'RightArm', 'pivot': [-5, 22, 0]},
                {'name': 'LeftArm', 'parent': 'root', 'pivot': [5, 22, 0]}])
            report = self.inspect(path)
            args = [str(EXE), '--animation-sets', str(path)]
            body = json.loads(subprocess.check_output(args, encoding='utf-8', timeout=5))['body']
        self.assertEqual({report['body_bones'][name] for name in report['melee_spear_arms']},
                         {'RightArm', 'RightArm3', 'RightArm4'})
        bones = body['animations']['hold_mainhand:lance']['bones']
        self.assertEqual(bones['RightArm3'], bones['RightArm'])
        self.assertNotIn('RightArm4', bones)
        source = next(bone for bone in report['geometry']['minecraft:geometry'][0]['bones'] if bone['name'] == 'rightarm')
        self.assertNotIn('cubes', source)
        self.assertNotIn('rightarm', report['arm_carriers'])

    def test_default_weapon_tracks_follow_independent_arm_but_leave_authored_clips_and_extra_grips_alone(self):
        bones = [{'name':'root'}, {'name':'RightArm','parent':'root'}, {'name':'RightArm3','parent':'root'},
                 {'name':'RightArm4','parent':'RightArm'}, {'name':'RightHandLocator','parent':'RightArm'},
                 {'name':'RightHandLocator3','parent':'RightArm3'}, {'name':'RightHandLocator2','parent':'RightArm'}]
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [], body_bones=bones)
            def clips():
                return self.inspect(path, '--animation-sets')['body']['animations']
            merged = clips()
            for action in ('hold_mainhand$minecraft:mace', 'swing$minecraft:mace',
                           'hold_mainhand:lance', 'swing:lance', 'use_mainhand:lance'):
                tracks = merged[action]['bones']
                self.assertEqual(tracks['RightArm'], tracks['RightArm3'])
                self.assertEqual(tracks['RightHandLocator'], tracks['RightHandLocator3'])
                self.assertNotIn('RightArm4', tracks)
                self.assertNotIn('RightHandLocator2', tracks)
            custom = {'bones': {'RightArm': {'rotation': [1,2,3]}}}
            self.fixture(directory, [], {'main': {'swing$minecraft:mace': custom}}, bones)
            self.assertEqual(clips()['swing$minecraft:mace']['bones'], custom['bones'])

    def test_zero_texture_dimensions_use_ysm_default_without_division_by_zero(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [{'name': 'RightArm', 'cubes': [
                {'origin': [0, 0, 0], 'size': [4, 12, 4], 'uv': [8, 16]}]}])
            for name in ['main.json', 'arm.json']:
                file = path / name
                document = json.loads(file.read_text(encoding='utf-8'))
                document['minecraft:geometry'][0]['description'].update(texture_width=0, texture_height=0)
                file.write_text(json.dumps(document), encoding='utf-8')
            report = self.inspect(path)
        geometry = report['geometry']['minecraft:geometry'][0]
        self.assertEqual(geometry['description']['texture_width'], 64)
        self.assertEqual(geometry['description']['texture_height'], 64)
        cube = next(bone for bone in geometry['bones'] if bone['name'] in report['arm_bones'])['cubes'][0]
        self.assertEqual(cube['uv']['north']['uv'], [12, 20])

    def test_native_head_keeps_authored_parent_pivot_rotation_and_children(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [], body_bones=[
                {'name': 'Root', 'pivot': [0, 0, 0]},
                {'name': 'Head1', 'parent': 'Root', 'pivot': [1, 20, 3]},
                {'name': 'Head', 'parent': 'Root', 'pivot': [2, 24, 4], 'rotation': [5, 6, 7]},
                {'name': 'Hair', 'parent': 'Head', 'pivot': [2, 25, 4]},
                {'name': 'RightHandLocator', 'parent': 'Head1', 'pivot': [3, 15, 2]}])
            report = self.inspect(path)
        native = {bone['name']: bone for bone in report['geometry']['minecraft:geometry'][0]['bones']}
        self.assertEqual(report['head_locator'], 'Head')
        source_head = next(name for name, logical in report['body_bones'].items() if logical == 'Head')
        root = next(name for name, logical in report['body_bones'].items() if logical == 'Root')
        self.assertEqual(native[source_head]['parent'], root)
        self.assertEqual(native['__ysm_world_head']['parent'], source_head)
        self.assertEqual(native['__ysm_world_head']['pivot'], [2, 24, 4])
        for frame in ('head', '__ysm_camera_head'):
            self.assertEqual(native[frame]['parent'], 'body')
            self.assertEqual(native[frame]['pivot'], [0, 24, 0])
            self.assertNotIn('cubes', native[frame])
        self.assertEqual(native[source_head]['rotation'], [5, 6, 7])
        self.assertNotIn('rotation', native['head'])
        self.assertNotIn('cubes', native['head'])
        self.assertNotIn('head', report['body_bones'])
        hair = next(name for name, logical in report['body_bones'].items() if logical == 'Hair')
        self.assertEqual(native[hair]['parent'], source_head)
        self.assertNotEqual(native['__ysm_world_rightitem']['parent'], source_head)
        self.assertEqual(report['item_locators'], {'rightitem': 'RightHandLocator'})

    def test_native_head_accepts_numeric_suffix_but_not_other_case_or_words(self):
        for names, expected in [(['head', 'Heads', 'Head2'], 'Head2'), (['head', 'Heads'], None)]:
            with self.subTest(names=names), tempfile.TemporaryDirectory() as directory:
                path = self.fixture(directory, [], body_bones=[{'name': 'Root', 'pivot': [0, 0, 0]}] + [
                    {'name': name, 'parent': 'Root', 'pivot': [0, 20, 0]} for name in names])
                report = self.inspect(path)
            self.assertEqual(report['head_locator'], expected or '')
            native = {bone['name']: bone for bone in report['geometry']['minecraft:geometry'][0]['bones']}
            parent = next(name for name, logical in report['body_bones'].items() if logical == expected) if expected else report['body_root']
            self.assertEqual(native['__ysm_world_head']['parent'], parent)
            self.assertNotIn('cubes', native['head'])
            self.assertNotIn('head', report['body_bones'])

    def test_negative_geometry_texture_dimension_is_rejected(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [])
            file = path / 'arm.json'
            document = json.loads(file.read_text(encoding='utf-8'))
            document['minecraft:geometry'][0]['description']['texture_height'] = -1
            file.write_text(json.dumps(document), encoding='utf-8')
            result = subprocess.run([str(EXE), str(path)], capture_output=True, encoding='utf-8')
        self.assertNotEqual(result.returncode, 0)
        self.assertIn('Invalid geometry texture dimensions', result.stderr)

    def test_first_person_part_roots_are_exact_case_sensitive_names(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [
                {'name': 'LeftArm1', 'pivot': [5, 22, 0]},
                {'name': 'child', 'parent': 'LeftArm1', 'pivot': [5, 18, 0]},
                {'name': 'LeftArms', 'pivot': [0, 0, 0]},
                {'name': 'leftarm', 'pivot': [0, 0, 0]}])
            report = self.inspect(path)
        self.assertEqual(report['arm_bones'], {})
        self.assertEqual(report['arm_carriers'], [])

    def test_box_uvs_expand_before_rescaling_both_axes(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [{'name': 'RightArm', 'pivot': [-5, 22, 0],
                'cubes': [{'origin': [-8, 10, -2], 'size': [4, 12, 4], 'uv': [8, 16]}]}])
            report = self.inspect(path)
        alias = next(iter(report['arm_bones']))
        cube = next(bone for bone in report['geometry']['minecraft:geometry'][0]['bones'] if bone['name'] == alias)['cubes'][0]
        self.assertEqual(cube['uv']['north'], {'uv': [24, 40], 'uv_size': [8, 24]})
        self.assertEqual(cube['uv']['down'], {'uv': [32, 40], 'uv_size': [8, -8]})

    def test_exact_arm_root_keeps_its_children_and_ignores_outside_parent_transform(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [
                {'name': 'outside', 'pivot': [50, 50, 50], 'rotation': [20, 30, 40]},
                {'name': 'LeftArm', 'parent': 'outside', 'pivot': [5, 22, 0], 'rotation': [1, 2, 3]},
                {'name': 'LeftArm1', 'parent': 'LeftArm', 'pivot': [5, 18, 0], 'rotation': [9, 8, 7]},
                {'name': 'Background1', 'pivot': [0, 0, 0]}])
            report = self.inspect(path)
        self.assertEqual(set(report['arm_bones'].values()), {'LeftArm', 'LeftArm1'})
        native = {bone['name']: bone for bone in report['geometry']['minecraft:geometry'][0]['bones']}
        left = next(name for name, logical in report['arm_bones'].items() if logical == 'LeftArm')
        self.assertEqual(native[left]['parent'], 'leftarm')
        self.assertNotIn('rotation', native[left])
        self.assertEqual(native[left]['pivot'], [5, 22, 0])
        child = next(name for name, logical in report['arm_bones'].items() if logical == 'LeftArm1')
        self.assertEqual(native[child]['parent'], left)
        self.assertEqual(native[child]['rotation'], [9, 8, 7])

    def test_mapped_arms_choose_each_side_separately_and_exclude_world_only_props(self):
        def arm(name, x, width, parent=None):
            result = {'name': name, 'pivot': [x, 22, 0], 'cubes': [
                {'origin': [x, 15, 0], 'size': [width, 7, 2], 'uv': [4, 8]}]}
            if parent:
                result['parent'] = parent
            return result
        with tempfile.TemporaryDirectory() as directory:
            body = [{'name': 'Root'}, arm('LeftArm', 5, 4, 'Root'), arm('RightArm', -5, 4, 'Root'),
                    arm('Staff', -5, 7, 'RightArm')]
            hands = [arm('LeftArm', 5, 2), arm('RightArm', -5, 3)]
            report = self.inspect(self.fixture(directory, hands, body_bones=body))
        geometry = report['geometry']['minecraft:geometry'][0]['bones']
        mapped = {report['arm_bones'][b['name']]: b for b in geometry if b['name'] in report['arm_bones']}
        self.assertEqual(set(mapped), {'LeftArm', 'RightArm'})
        self.assertEqual(mapped['LeftArm']['cubes'][0]['size'], [2, 7, 2])
        self.assertEqual(mapped['RightArm']['cubes'][0]['size'], [3, 7, 2])
        self.assertIn('Staff', report['body_bones'].values())

    def test_background_is_an_independent_part_with_declared_geometry(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [
                {'name': 'RightArm', 'pivot': [-5, 22, 0]},
                {'name': 'Background', 'pivot': [1, 2, 3], 'rotation': [7, 8, 9]},
                {'name': 'panel', 'parent': 'Background', 'pivot': [1, 1, 1]}])
            report = self.inspect(path)
        background = {name: logical for name, logical in report['arm_bones'].items()
                      if report['arm_parts'][name] == '__ysm_fp_background'}
        self.assertEqual(set(background.values()), {'Background', 'panel'})
        native = {bone['name']: bone for bone in report['geometry']['minecraft:geometry'][0]['bones']}
        root = next(name for name, logical in background.items() if logical == 'Background')
        self.assertEqual(native[root]['parent'], '__ysm_fp_background')
        self.assertEqual(native[root]['pivot'], [1, 2, 3])
        self.assertEqual(native[root]['rotation'], [7, 8, 9])

    def test_arm_file_is_body_animation_and_fp_arm_is_separate(self):
        with tempfile.TemporaryDirectory() as directory:
            path = self.fixture(directory, [], {
                'main': {'idle': {}}, 'arm': {'hold_mainhand:sword': {}},
                'fp_arm': {'parallel0': {}}, 'extra': {'extra0': {}}})
            report = self.inspect(path, '--animation-sets')
        for target, authored in [('body', {'idle', 'hold_mainhand:sword', 'extra0'}),
                                 ('first_person', {'parallel0'})]:
            document = report[target]
            self.assertEqual(set(document['animations']) - set(document['ysm_fallback_animations']), authored)
            for name in authored:
                self.assertEqual(document['animations'][name], {})


if __name__ == '__main__':
    unittest.main()
