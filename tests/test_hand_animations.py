import json
import os
import pathlib
import subprocess
import tempfile
import unittest

from test_import import EXE, SAMPLE


class HandAnimationTests(unittest.TestCase):
    def test_equipment_arm_owner_after_pickup_and_switching_addons(self):
        gun = {'id': 'tacz:modern_kinetic_gun', 'tacz_gun': True}
        addon = {'id': 'example:wrench'}
        rifle = {'type': 'rifle', 'gun_id': 'tacz:ak47'}
        clips = {'tac:hold:rifle': {}}
        def held(main, off=None, **state):
            return dict(items=[main, off or {}], **state)
        frames = [held(gun, addon, tacz_state=rifle), held({}), held({}, addon),
                  held(gun, addon), held(gun, addon, tacz_state=rifle),
                  held(gun, addon, tacz_state=rifle, native_tacz_arms=False),
                  held(gun, addon, tacz_state={'type': 'pistol'}, native_tacz_arms=False),
                  held(addon), held({'id': 'minecraft:wooden_sword'})]
        rows = self.run_frames(clips, [dict(frame, time=i / 10) for i, frame in enumerate(frames)])
        self.assertEqual([r['equipment_arm_source'] for r in rows],
                         ['model', 'model', 'addon', 'tacz_native', 'model', 'model', 'model', 'addon', 'model'])
        self.assertTrue(rows[4]['authored_gun_pose'])

    def test_java_tacz_specific_clip_matches_the_current_pose_and_crawl_speed(self):
        item = {'id': 'tacz:modern_kinetic_gun', 'tacz_gun': True}
        gun = {'gun_id': 'tacz:ak47', 'type': 'smg', 'aim': 1, 'fire_cooldown_ms': 80}
        names = ['tac:aim$tacz:ak47', 'tac:aim:rifle', 'tac:aim:fire$tacz:ak47',
                 'tac:fire$tacz:ak47', 'tac:hold$other:gun', 'tac:climb:rifle',
                 'tac:climbing:rifle', 'tac:climbing:fire:rifle', 'tac:run:rifle', 'tac:run:smg']
        clips = {name: {} for name in names}
        def active(**overrides):
            frame = dict(time=0, items=[item], tacz_state=gun)
            frame.update(overrides)
            return [layer['name'] for layer in self.run_frames(clips, [frame])[0]['layers']]
        self.assertEqual(active(), ['tac:aim$tacz:ak47', 'tac:aim:fire$tacz:ak47'])
        self.assertEqual(active(climbing=True, moving=False), ['tac:climbing:rifle', 'tac:climbing:fire:rifle'])
        self.assertEqual(active(climbing=True, moving=True), ['tac:climb:rifle', 'tac:aim:fire$tacz:ak47'])
        self.assertEqual(active(tacz_crawling=True), ['tac:climbing:rifle', 'tac:climbing:fire:rifle'])
        self.assertEqual(active(tacz_crawling=True, moving=True), ['tac:climb:rifle', 'tac:aim:fire$tacz:ak47'])
        self.assertEqual(active(tacz_crawling=True, items=[{'id': 'minecraft:stick'}]), [])
        self.assertEqual(active(sprinting=True, tacz_state=dict(gun, aim=0, fire_cooldown_ms=0)), ['tac:run:rifle'])

    def test_java_tacz_fire_channel_finishes_recoil_after_cooldown_and_stops_on_weapon_change(self):
        item = {'id': 'tacz:modern_kinetic_gun', 'tacz_gun': True}
        clips = {'tac:hold:rifle': {}, 'tac:hold:fire:rifle': {
            'loop': True, 'animation_length': 0.45, 'timeline': {'0.44': 'v.finished_recoil += 1;'}}}
        sequence = [(0, 90, 'a'), (.12, 0, 'a'), (.46, 0, 'a'), (.47, 0, 'a'), (.5, 90, 'a'), (.55, 0, 'b')]
        frames = [dict(time=t, items=[dict(item, identity=gun_id)],
                       tacz_state=dict(type='rifle', gun_id=gun_id, fire_cooldown_ms=cooldown))
                  for t, cooldown, gun_id in sequence]
        output = self.run_frames(clips, frames)
        fire = [[(layer['name'], layer['restart']) for layer in row['layers'] if layer['owner'] == 'hand.fire']
                for row in output]
        self.assertEqual(fire, [[('tac:hold:fire:rifle', True)], [('tac:hold:fire:rifle', False)],
                                [('tac:hold:fire:rifle', False)], [], [('tac:hold:fire:rifle', True)], []])
        self.assertEqual(output[-1]['variables']['variable.finished_recoil'], 1)

    def test_tacz_melee_preempts_fire_and_restarts_on_cooldown_edges(self):
        item = {'id': 'tacz:modern_kinetic_gun', 'tacz_gun': True}
        clips = {name: {'animation_length': .45} for name in
                 ['tac:reload:rifle', 'tac:melee:rifle', 'tac:fire:rifle', 'tac:melee:pistol', 'tac:melee:rpg']}
        samples = [
            (.0, True, 'sniper', dict(fire_cooldown_ms=90, melee_cooldown_ms=200, reloading=True)),
            (.1, True, 'sniper', dict(fire_cooldown_ms=50, melee_cooldown_ms=100)),
            (.2, True, 'sniper', dict(fire_cooldown_ms=70, melee_cooldown_ms=50)),
            (.3, True, 'sniper', dict(melee_cooldown_ms=200)),
            (.4, False, 'sniper', dict(melee_cooldown_ms=200)),
            (.5, True, 'sniper', dict(melee_cooldown_ms=50)),
            (.1, True, 'sniper', dict(melee_cooldown_ms=50)),
            (.2, True, 'pistol', dict(melee_cooldown_ms=200)),
            (.3, True, 'rpg', dict(melee_cooldown_ms=200)),
            (.4, True, 'rifle', dict(shot_pulse=True)),
        ]
        frames = [dict(time=time, enabled=enabled, items=[dict(item, identity=kind)],
                       tacz_state=dict(type=kind, **state)) for time, enabled, kind, state in samples]
        rows = self.run_frames(clips, frames)
        self.assertEqual([[(layer['name'], layer['restart']) for layer in row['layers']
                           if layer['owner'] == 'hand.fire'] for row in rows], [
            [('tac:reload:rifle', True)], [('tac:melee:rifle', True)], [('tac:melee:rifle', False)],
            [('tac:melee:rifle', True)], [], [('tac:melee:rifle', True)], [('tac:melee:rifle', True)],
            [('tac:melee:pistol', True)], [('tac:melee:rpg', True)], [('tac:fire:rifle', True)],
        ])

    def test_tacz_events_do_not_trigger_vanilla_use_at_rest_or_during_sleep(self):
        item = {'id': 'tacz:modern_kinetic_gun', 'tacz_gun': True}
        clips = {name: {} for name in ['tac:hold:rifle', 'tac:fire:rifle', 'tac:reload:rifle',
                                       'use_mainhand$tacz:modern_kinetic_gun']}
        states = [{}, {'fire_cooldown_ms': 90}, {'fire_cooldown_ms': 25},
                  {'fire_cooldown_ms': 90}, {'reloading': True}, {'reloading': True}]
        frames = [dict(time=i * .03, items=[item], tacz_state=dict(type='rifle', **state))
                  for i, state in enumerate(states)]
        frames[-1]['sleeping'] = True
        frames[1]['using_hand'] = frames[2]['using_hand'] = frames[3]['using_hand'] = 0
        output = self.run_frames(clips, frames)
        self.assertFalse(any(l['owner'] == 'hand.use' for f in output for l in f['layers']))
        use = [[(l['name'], l['restart']) for l in f['layers'] if l['owner'] == 'hand.fire'] for f in output]
        self.assertEqual(use, [[], [('tac:fire:rifle', True)], [('tac:fire:rifle', False)],
                               [('tac:fire:rifle', True)], [('tac:reload:rifle', True)], []])

    def test_tacz_aim_under_native_use_and_partial_model_fallbacks(self):
        item = {'id': 'tacz:modern_kinetic_gun', 'tacz_gun': True}
        gun = {'gun_id': 'tacz:ak47', 'type': 'rifle', 'aim': 1, 'fire_cooldown_ms': 80}
        frame = dict(time=0, items=[item], tacz_state=gun, using_hand=0)
        clips = {name: {} for name in ('tac:hold$tacz:ak47', 'tac:aim:rifle', 'tac:fire:rifle')}
        def names(f):
            return [l['name'] for l in self.run_frames(clips, [f])[0]['layers']]
        self.assertEqual(names(frame), ['tac:aim:rifle', 'tac:fire:rifle'])
        del clips['tac:aim:rifle']
        self.assertEqual(names(dict(frame, using_hand=-1)), ['tac:hold$tacz:ak47', 'tac:fire:rifle'])
        self.assertEqual(names(dict(frame, items=[{'id': 'example:custom'}], using_hand=-1)), [])

    def test_partial_gun_clips_only_own_an_arm_pose_they_can_play(self):
        item = {'id': 'tacz:modern_kinetic_gun', 'tacz_gun': True}
        clips = {'tac:hold:pistol': {}, 'tac:reload:rifle': {'animation_length': .3}}
        def frame(t, family, **state):
            return dict(time=t, items=[item], tacz_state=dict(type=family, **state))
        rows = self.run_frames(clips, [frame(0, 'rifle'), frame(.1, 'rifle', reloading=True),
                                      frame(.6, 'rifle'), frame(.7, 'rifle'), frame(1, 'pistol')])
        self.assertEqual([row['authored_gun_pose'] for row in rows], [False, True, True, False, True])

    def test_author_gun_actions_take_precedence_over_merged_defaults(self):
        item = {'id': 'tacz:modern_kinetic_gun', 'tacz_gun': True}
        defaults = ['tac:hold:rifle', 'tac:reload:rifle']
        clips = dict.fromkeys(defaults, {})
        clips['tac:reload'] = {'animation_length': .3}
        frames = [dict(time=t, items=[item], tacz_state=dict(type='rifle', reloading=reload))
                  for t, reload in [(0, False), (.1, True), (.6, False), (.7, False)]]
        rows = self.run_frames(clips, frames, fallbacks=defaults)
        self.assertEqual(rows[0]['layers'][0]['name'], 'tac:hold:rifle')
        self.assertEqual(rows[1]['layers'][-1]['name'], 'tac:reload')
        self.assertEqual([row['authored_gun_pose'] for row in rows], [False, True, True, False])

    def run_frames(self, clips, frames, origin='', fallbacks=(), container=0):
        with tempfile.TemporaryDirectory() as folder:
            path = pathlib.Path(folder) / 'hands.json'
            path.write_text(json.dumps({'animations': clips, 'ysm_origin_version': origin,
                                        'ysm_fallback_animations': fallbacks, 'ysm_binary_container_version': container}), encoding='utf-8')
            result = subprocess.run([str(EXE), '--hand-animation-file', str(path), json.dumps({'frames': frames})],
                                    capture_output=True, encoding='utf-8', timeout=5)
            self.assertEqual(result.returncode, 0, result.stderr)
            report = json.loads(result.stdout)
            self.assertEqual(report['expression_failures'], 0, report)
            self.assertEqual(report['compile_diagnostics'], [], report)
            return report['frames']

    def test_identifier_then_declared_tag_then_category_then_use_action(self):
        clips = {name: {'loop': True} for name in [
            'hold_mainhand:mace', 'hold_mainhand:eat', 'hold_mainhand#tools:z',
            'hold_mainhand#tools:a', 'hold_mainhand$minecraft:mace']}
        item = {'id': 'minecraft:mace', 'category': 'mace', 'use_action': 'eat', 'tags': ['tools:a', 'tools:z']}
        frames = [{'time': i, 'items': [dict(item, **change)]} for i, change in enumerate([
            {}, {'id': 'test:tool'}, {'id': 'test:tool', 'tags': []},
            {'id': 'test:tool', 'tags': [], 'category': ''}])]
        names = [f['layers'][0]['name'] for f in self.run_frames(clips, frames)]
        self.assertEqual(names, ['hold_mainhand$minecraft:mace', 'hold_mainhand#tools:z', 'hold_mainhand:mace', 'hold_mainhand:eat'])

    def test_native_spears_do_not_play_trident_or_generic_hand_animations(self):
        clips = {name: {} for name in ('hold_mainhand:spear', 'swing:spear', 'use_mainhand:spear',
                                      'swing_hand', 'use_mainhand')}
        materials = ('wooden', 'stone', 'copper', 'iron', 'golden', 'diamond', 'netherite')
        frames = [dict(time=index * 4 + phase, native_bedrock=True, items=[{'id': f'minecraft:{material}_spear'}],
                       swinging_hand=swing, using_hand=use)
                  for index, material in enumerate(materials)
                  for phase, (swing, use) in enumerate([(-1, -1), (0, -1), (-1, 0), (-1, -1)])]
        result = self.run_frames(clips, frames)
        self.assertTrue(all(f['native_melee_spear_pose'] and not f['layers'] for f in result))

    def test_native_spear_prefers_author_selectors_and_leaves_trident_on_legacy_category(self):
        clips = {name: {} for name in ('hold_mainhand:spear', 'hold_mainhand:melee_spear',
                                      'hold_mainhand#minecraft:is_spear', 'hold_mainhand$minecraft:wooden_spear')}
        items = [{'id': 'minecraft:wooden_spear'}, {'id': 'minecraft:stone_spear'},
                 {'id': 'test:lance', 'tags': ['minecraft:is_spear']}, {'id': 'minecraft:trident'},
                 {'id': 'test:wooden_spear'}]
        frames = [dict(time=i, native_bedrock=True, items=[item]) for i, item in enumerate(items)]
        names = lambda result: [[l['name'] for l in f['layers']] for f in result]
        self.assertEqual(names(self.run_frames(clips, frames)), [
            ['hold_mainhand$minecraft:wooden_spear'], ['hold_mainhand#minecraft:is_spear'],
            ['hold_mainhand#minecraft:is_spear'], ['hold_mainhand:spear'], []])
        del clips['hold_mainhand#minecraft:is_spear']
        self.assertEqual(names(self.run_frames(clips, frames[1:3])), [['hold_mainhand:melee_spear']] * 2)

    def test_native_spear_uses_authored_actions_only_in_the_matching_phase(self):
        clips = {name: {'loop': True} for name in ('hold_mainhand:melee_spear', 'swing:melee_spear')}
        item = {'id': 'minecraft:wooden_spear', 'use_action': 'spear'}
        states = [(-1, -1), (0, -1), (0, 0), (-1, -1)]
        frames = self.run_frames(clips, [dict(time=i, native_bedrock=True, items=[item], swinging_hand=swing, using_hand=use)
                                         for i, (swing, use) in enumerate(states)])
        self.assertEqual([f['native_melee_spear_pose'] for f in frames], [False, False, True, False])
        self.assertEqual([[l['name'] for l in f['layers']] for f in frames], [
            ['hold_mainhand:melee_spear'], ['swing:melee_spear'], [], ['hold_mainhand:melee_spear']])

    def test_official_lance_precedes_trident_and_keeps_authored_preview_selectors(self):
        official = 'hold_mainhand:lance'
        legacy = 'hold_mainhand:melee_spear'
        java_tag = 'hold_mainhand#minecraft:spears'
        clips = {name: {'loop': True} for name in (official, legacy, 'hold_mainhand:spear')}
        frame = {'time': 0, 'native_bedrock': True, 'items': [{'id': 'minecraft:copper_spear'}]}
        self.assertEqual(self.run_frames(clips, [frame])[0]['layers'][0]['name'], official)
        self.assertEqual(self.run_frames(clips, [frame], fallbacks=[official])[0]['layers'][0]['name'], legacy)
        clips[java_tag] = {'loop': True}
        self.assertEqual(self.run_frames(clips, [frame], fallbacks=[official])[0]['layers'][0]['name'], java_tag)

    def test_source_model_without_lance_uses_embedded_ysms_hold_jab_and_charge(self):
        mainhand = {'id': 'minecraft:wooden_spear'}
        trident = {'id': 'minecraft:trident'}
        states = [(mainhand, -1, -1), (mainhand, 0, -1), (mainhand, -1, 0), (mainhand, -1, -1), (trident, -1, 0)]
        frames = [dict(time=i, native_bedrock=True, items=[item], swinging_hand=swing, using_hand=use)
                  for i, (item, swing, use) in enumerate(states)]
        run = subprocess.run([str(EXE), '--hand-animations', str(SAMPLE), json.dumps({'frames': frames})],
                             capture_output=True, encoding='utf-8', timeout=10)
        self.assertEqual(run.returncode, 0, run.stderr)
        report = json.loads(run.stdout)['frames']
        for frame, name in zip(report, ['hold_mainhand:lance', 'swing:lance', 'use_mainhand:lance',
                                        'hold_mainhand:lance', 'use_mainhand:spear']):
            self.assertIn(name, [layer['name'] for layer in frame['layers']])
            self.assertFalse(frame['native_melee_spear_pose'])

    def test_native_crossbow_load_aim_fire_and_reload_authored_timeline(self):
        clips = {name: {'loop': True, 'timeline': {'0': f'v.aimbow={aim};'}} for name, aim in (
            ('hold_mainhand:crossbow', 0), ('use_mainhand:crossbow', 1), ('hold_mainhand:charged_crossbow', 1))}
        states = [(-1, False), (0, False), (-1, True), (-1, True), (-1, False), (0, False), (-1, True)]
        frames = self.run_frames(clips, [dict(time=i, native_bedrock=True, using_hand=use,
                                              items=[{'id': 'minecraft:crossbow', 'charged': charged}])
                                         for i, (use, charged) in enumerate(states)])
        self.assertEqual([f['layers'][-1]['name'] for f in frames], [
            'hold_mainhand:crossbow', 'use_mainhand:crossbow', 'hold_mainhand:charged_crossbow',
            'hold_mainhand:charged_crossbow', 'hold_mainhand:crossbow', 'use_mainhand:crossbow', 'hold_mainhand:charged_crossbow'])
        self.assertEqual([f['variables']['variable.aimbow'] for f in frames], [0, 1, 1, 1, 0, 1, 1])

    def test_empty_hand_and_unknown_item_do_not_substitute_idle(self):
        clips = {'idle': {'bones': {'root': {'position': [2, 0, 0]}}},
                 'hold_mainhand:empty': {'loop': True, 'bones': {'root': {'position': [4, 0, 0]}}}}
        frames = self.run_frames(clips, [{'time': 0}, {'time': 1, 'items': [{'id': 'test:unknown'}]}])
        self.assertEqual(frames[0]['pose']['root']['position'][0], 4)
        self.assertEqual(frames[1]['layers'], [])
        self.assertEqual(frames[1]['pose']['root']['position'][0], 2)

    def test_hold_clock_advances_while_use_hides_its_queues_and_resumes_without_restart(self):
        clips = {name: {'loop': True, 'animation_length': 10} for name in ['hold_mainhand:bow', 'use_mainhand:bow']}
        item = {'id': 'minecraft:bow', 'category': 'bow'}
        frames = self.run_frames(clips, [{'time': t, 'items': [item], 'using_hand': hand}
                                        for t, hand in [(0, -1), (1, -1), (2, 0), (5, 0), (6, -1)]])
        hold = [l for f in frames for l in f['layers'] if l['owner'] == 'hand.hold_mainhand']
        self.assertEqual([l['time'] for l in hold], [0, 1, 6])
        self.assertEqual([l['restart'] for l in hold], [True, False, False])
        for f in frames[2:4]:
            self.assertNotIn('hand.hold_mainhand', [l['owner'] for l in f['layers']])
        self.assertEqual(frames[3]['layers'][-1]['time'], 3)
        self.assertEqual(len(frames[4]['layers']), 1)

    def test_item_change_restarts_same_clip_and_zero_time_instruction(self):
        clips = {'hold_mainhand:sword': {'loop': True, 'timeline': {'0': 'v.n+=1;'}}}
        item = {'id': 'minecraft:wooden_sword', 'category': 'sword'}
        frames = self.run_frames(clips, [{'time': 0, 'items': [dict(item, identity=identity)]}
                                        for identity in ['slot0', 'slot0', 'slot1', 'slot1']])
        self.assertEqual([f['variables']['variable.n'] for f in frames], [1, 1, 2, 2])

    def test_repeated_use_restarts_after_release_even_at_same_time(self):
        clips = {'use_mainhand': {'loop': True, 'timeline': {'0': 'v.n+=1;'}}}
        frames = self.run_frames(clips, [{'time': 0, 'using_hand': hand} for hand in [0, 0, -1, 0]])
        self.assertEqual([f['variables']['variable.n'] for f in frames], [1, 1, 1, 2])
        self.assertTrue(frames[-1]['layers'][-1]['restart'])

    def test_swing_continues_after_input_and_restarts_on_next_swing(self):
        clips = {'swing:sword': {'loop': 'hold_on_last_frame', 'animation_length': 1,
                                'timeline': {'0': 'v.n+=1;'}, 'bones': {'arm': {'rotation': ['q.anim_time', 0, 0]}}}}
        item = {'id': 'minecraft:iron_sword', 'category': 'sword'}
        frames = self.run_frames(clips, [{'time': t, 'items': [item], 'swinging_hand': hand, 'swing_progress': phase}
                                        for t, hand, phase in [(0, 0, 1), (0.2, 0, 4), (0.3, -1, 0),
                                                               (0.4, 0, 1), (0.6, 0, 4), (0.7, 0, 1), (2, -1, 0)]])
        self.assertEqual([f['variables']['variable.n'] for f in frames], [1, 1, 1, 2, 2, 3, 3])
        self.assertAlmostEqual(frames[2]['pose']['arm']['rotation'][0], 0.3)
        self.assertEqual(frames[-1]['pose']['arm']['rotation'][0], 1)

    def test_offhand_mainhand_swing_use_order_and_other_bones_survive(self):
        clips = {name: {'loop': True, 'bones': {bone: {'position': [value, 0, 0]}}} for name, bone, value in [
            ('idle', 'leg', 7), ('hold_offhand:bow', 'arm', 1), ('hold_mainhand:sword', 'arm', 2),
            ('swing:sword', 'arm', 3), ('use_offhand:bow', 'arm', 4)]}
        items = [{'id': 'minecraft:iron_sword', 'category': 'sword'}, {'id': 'minecraft:bow', 'category': 'bow'}]
        frames = self.run_frames(clips, [{'time': 0, 'items': items},
                                        {'time': 0.1, 'items': items, 'swinging_hand': 0, 'using_hand': 1}])
        self.assertEqual([l['owner'] for l in frames[0]['layers']], ['hand.hold_offhand', 'hand.hold_mainhand'])
        self.assertEqual([l['owner'] for l in frames[1]['layers']], ['hand.swing', 'hand.use'])
        self.assertEqual(frames[1]['pose']['arm']['position'][0], 4)
        self.assertEqual(frames[1]['pose']['leg']['position'][0], 7)

    def test_charged_crossbow_and_fishing_take_priority(self):
        clips = {name: {} for name in ['hold_mainhand:charged_crossbow', 'hold_mainhand:fishing', 'hold_mainhand$minecraft:crossbow']}
        frames = self.run_frames(clips, [{'time': 0, 'items': [{'id': 'minecraft:crossbow', 'charged': True}]},
                                        {'time': 1, 'items': [{'id': 'minecraft:fishing_rod', 'fishing': True}]}])
        self.assertEqual([f['layers'][0]['name'] for f in frames], ['hold_mainhand:charged_crossbow', 'hold_mainhand:fishing'])

    def test_equipment_change_retires_final_swing_pose_and_prop(self):
        clips = {'idle': {'bones': {'blade': {'scale': 0}}},
                 'swing:sword': {'loop': 'hold_on_last_frame', 'animation_length': 1, 'bones': {'blade': {'scale': 1}}}}
        sword = {'id': 'minecraft:iron_sword', 'category': 'sword'}
        frames = self.run_frames(clips, [{'time': 0, 'items': [sword], 'swinging_hand': 0},
                                        {'time': 2, 'items': [sword]}, {'time': 3}])
        self.assertEqual(frames[1]['pose']['blade']['scale'], [1, 1, 1])
        self.assertEqual(frames[2]['pose']['blade']['scale'], [0, 0, 0])
        self.assertEqual(frames[2]['layers'], [])

    def test_preview_disables_and_reactivation_restarts_hand_events(self):
        clips = {'hold_mainhand:empty': {'loop': True, 'timeline': {'0': 'v.n+=1;'}}}
        frames = self.run_frames(clips, [{'time': 0}, {'time': 1, 'enabled': False}, {'time': 2}])
        self.assertEqual(frames[1]['layers'], [])
        self.assertEqual(frames[2]['variables']['variable.n'], 2)
        self.assertEqual(frames[2]['layers'][0]['time'], 0)

    def test_supplied_package_sword_selection_reveals_authored_prop(self):
        context = {'frames': [{'time': 0}, {'time': 0.2, 'items': [{'id': 'minecraft:wooden_sword', 'category': 'sword'}]}]}
        result = subprocess.run([str(EXE), '--hand-animations', str(SAMPLE), json.dumps(context)],
                                capture_output=True, encoding='utf-8', timeout=5)
        self.assertEqual(result.returncode, 0, result.stderr)
        report = json.loads(result.stdout)
        self.assertEqual(report['expression_failures'], 0, report)
        self.assertEqual(report['frames'][0]['pose']['MiaoJian']['scale'], [0, 0, 0])
        self.assertIn('hold_mainhand:sword', [l['name'] for l in report['frames'][1]['layers']])
        self.assertTrue(all(v > 0 for v in report['frames'][1]['pose']['MiaoJian']['scale']))

    @unittest.skipUnless(os.environ.get('YSM_TEST_FIREFLY'), 'requires the original Firefly .ysm')
    def test_packed_firefly_weapon_tracks_stop_at_the_authored_tail(self):
        pack = os.environ['YSM_TEST_FIREFLY']
        data = json.loads(subprocess.check_output([EXE, '--animation-sets', pack]))['body']
        self.assertEqual(data['ysm_origin_version'], 0)
        self.assertGreaterEqual(data['ysm_binary_container_version'], 19)
        for item, category in [('diamond_sword','sword'),('diamond_axe','axe'),('bow','bow'),
                               ('diamond_pickaxe','pickaxe'),('shield','shield'),('trident','spear'),('mace','mace')]:
            with self.subTest(item=item):
                name = 'hold_mainhand:' + category if item != 'mace' else 'hold_mainhand$minecraft:mace'
                clip = data['animations'][name]
                self.assertNotIn(name, data['ysm_fallback_animations'])
                self.assertEqual(clip['loop'], 'hold_on_last_frame')
                frames = [dict(time=t,items=[dict(id='minecraft:'+item,category=category)]) for t in (0,.25,.75,2,4,5,6)]
                r = json.loads(subprocess.check_output([EXE,'--player-animations',pack,json.dumps(dict(frames=frames))]))
                self.assertEqual(r['expression_failures'], 0)
                layers = [f['controllers']['coded']['player.hold_mainhand'] for f in r['frames']]
                self.assertTrue(all(s['animation'] == name and s['cycle'] == 0 for s in layers))
                for s in layers[-3:]:
                    self.assertAlmostEqual(s['sample_time'], clip['animation_length'])

    def test_unset_binary_origin_uses_container_only_for_loop_compatibility(self):
        clip = {'loop': 'hold_on_last_frame', 'animation_length': .75,
                'bones': {'blade': {'position': {'0': [0,0,0], '.75': [8,0,0]}}}}
        items = [{'id': 'minecraft:diamond_sword', 'category': 'sword'}]
        for version, origin, hold in [(18,0,False), (19,0,True), (27,0,True), (32,18,False), (32,31,True)]:
            with self.subTest(container=version, origin=origin):
                frames = self.run_frames({'hold_mainhand:sword':clip},
                    [dict(time=t,items=items) for t in (0,.25,.75,1,3,6)], origin=origin, container=version)
                self.assertEqual(frames[-1]['pose']['blade']['position'][0] == 8, hold)

    def test_origin_version_boundary_selects_authored_or_legacy_hold_loop(self):
        clip = {'animation_length': 1, 'bones': {'arm': {'position': ['q.anim_time', 0, 0]}},
                'timeline': {'0': 'v.n+=1;'}}
        item = {'id': 'test:sword', 'category': 'sword'}
        versions = [('', True), ('  ', True), ('2.3.0', False), ('2.4.1', False),
                    ('2.4.2-snapshot', False), ('2.4.2-snapshot-31', False),
                    ('2.4.2-snapshot-32', True), ('2.4.2-SNAPSHOT-32+build', True),
                    ('2.4.2-rc1', False), ('2.4.2', True), ('2.4.2-final', True), ('3.0.0', True),
                    (0, False), (18, False), (19, True), (31, True)]
        for version, authored in versions:
            with self.subTest(origin=version):
                frames = self.run_frames({'hold_mainhand:sword': clip},
                                         [{'time': t, 'items': [item]} for t in [0, 1.25]], origin=version)
                if authored:
                    self.assertNotIn('arm', frames[-1]['pose'])
                    self.assertEqual(frames[-1]['variables']['variable.n'], 1)
                else:
                    self.assertAlmostEqual(frames[-1]['pose']['arm']['position'][0], 0.25)
                    self.assertEqual(frames[-1]['variables']['variable.n'], 2)

    def test_legacy_use_forces_loop_but_current_use_honors_hold_last_frame(self):
        clip = {'animation_length': 1, 'loop': 'hold_on_last_frame',
                'bones': {'arm': {'position': ['q.anim_time', 0, 0]}}}
        for version, expected in [('2.4.2-snapshot-31', 0.25), ('2.4.2-snapshot-32', 1)]:
            with self.subTest(origin=version):
                frames = self.run_frames({'use_mainhand': clip},
                                         [{'time': t, 'using_hand': 0} for t in [0, 1.25]], origin=version)
                self.assertEqual(frames[-1]['pose']['arm']['position'][0], expected)

    def test_legacy_swing_forces_once_while_current_swing_honors_authored_loop(self):
        clip = {'animation_length': 1, 'loop': True,
                'bones': {'arm': {'position': ['q.anim_time', 0, 0]}}, 'timeline': {'0': 'v.n+=1;'}}
        item = {'id': 'test:sword', 'category': 'sword'}
        for version, authored in [('2.4.2-snapshot-31', False), ('2.4.2-snapshot-32', True)]:
            with self.subTest(origin=version):
                frames = self.run_frames({'swing:sword': clip},
                                         [{'time': 0, 'items': [item], 'swinging_hand': 0},
                                          {'time': 1.25, 'items': [item]}], origin=version)
                if authored:
                    self.assertEqual(frames[-1]['pose']['arm']['position'][0], 0.25)
                    self.assertEqual(frames[-1]['variables']['variable.n'], 2)
                else:
                    self.assertNotIn('arm', frames[-1]['pose'])
                    self.assertEqual(frames[-1]['variables']['variable.n'], 1)


if __name__ == '__main__':
    unittest.main()
