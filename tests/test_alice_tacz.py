"""Replay the authored TaCZ controllers and weapon bones in the original Alice model."""
import json
import os
import subprocess
import unittest

from inspector import EXE


@unittest.skipUnless(os.environ.get('YSM_TEST_ALICE_PACKED'), 'requires the original Alice .ysm')
class AliceTaczTests(unittest.TestCase):
    ITEM = {'id': 'tacz:modern_kinetic_gun', 'tacz_gun': True}
    RPG = {'type': 'rpg', 'gun_id': 'tacz:rpg7'}

    def replay(self, phases):
        frames = []
        spans = []
        for count, gun in phases:
            start = len(frames)
            for _ in range(count):
                frame = {'time': len(frames) / 5}
                if gun is not None:
                    frame.update(items=[self.ITEM], tacz_state=gun)
                frames.append(frame)
            spans.append(slice(start, len(frames)))
        report = json.loads(subprocess.check_output([
            str(EXE), '--player-animations', os.environ['YSM_TEST_ALICE_PACKED'],
            json.dumps({'frames': frames}, separators=(',', ':')),
        ], timeout=120))
        self.assertEqual(report['expression_failures'], 0, report.get('evaluation_diagnostics'))
        self.assertEqual(len(report['frames']), len(frames))
        return [report['frames'][span] for span in spans]

    @staticmethod
    def states(frames, slot):
        return [row['controllers']['states'][f'player.parallel_{slot}']['state'] for row in frames]

    def test_rpg_deploy_aim_fire_reload_and_weapon_visibility(self):
        aim = dict(self.RPG, aim=1)
        fire = dict(aim, fire_cooldown_ms=200)
        hold, aiming, firing, aiming_again, firing_again, _, reload = self.replay([
            (13, self.RPG), (4, aim), (4, fire), (6, aim), (4, fire),
            (6, self.RPG), (13, dict(self.RPG, reloading=True)),
        ])
        deployed = self.states(hold, 6)
        self.assertIn('展开过渡RPG', deployed)
        self.assertIn(deployed[-1], ('炮展开待机RPG左', '炮展开待机RPG右'))
        self.assertEqual(hold[-1]['pose']['gun']['scale'], [1, 1, 1])
        self.assertEqual(hold[-1]['pose']['gun_']['scale'], [1, 1, 1])
        self.assertEqual(hold[-1]['pose']['RightHandLocator']['scale'], [0, 0, 0])
        self.assertEqual(set(self.states(aiming + aiming_again, 6)) & {'瞄准左RPG', '瞄准右RPG'},
                         {'瞄准左RPG', '瞄准右RPG'})
        self.assertEqual(set(self.states(firing + firing_again, 6)) & {'开炮左RPG', '开炮右RPG'},
                         {'开炮左RPG', '开炮右RPG'})
        self.assertIn('RPG换弹', self.states(reload, 6))

    def test_rpg_retracts_after_switching_to_other_weapons_or_empty_hand(self):
        switches = [
            dict(type='rifle', gun_id='tacz:ak47'),
            dict(type='sniper', gun_id='tacz:svd'),
            dict(type='smg', gun_id='tacz:uzi'),
            dict(type='pistol', gun_id='tacz:glock_17'),
            None,
        ]
        phases = [(13, gun) for other in switches for gun in (self.RPG, other)]
        reports = self.replay(phases)
        for i, other in enumerate(switches):
            with self.subTest(other=other):
                held, changed = reports[2*i:2*i+2]
                self.assertTrue(self.states(held, 6)[-1].startswith('炮展开'))
                self.assertIn('收起过渡RPG', self.states(changed, 6))
                self.assertEqual(self.states(changed, 6)[-1], 'default')

    def test_tangdao_and_aris_transitions_follow_the_authored_gun_ids(self):
        tangdao, cleared, aris, cleared_again = self.replay([
            (4, dict(type='rifle', gun_id='crh2ground:ztz100_tangdao')), (3, None),
            (4, dict(type='rifle', gun_id='crhbapack:abi_eshuh_system_aris')), (3, None),
        ])
        self.assertIn('拔刀待机', self.states(tangdao, 6))
        self.assertEqual(self.states(cleared, 6)[-1], 'default')
        self.assertIn('TAC', self.states(aris, 7))
        self.assertEqual(self.states(cleared_again, 7)[-1], 'default')

    def test_melee_clips_show_the_sword_for_all_three_weapon_families(self):
        guns = [
            dict(type='rifle', gun_id='tacz:ak47'),
            dict(type='pistol', gun_id='tacz:glock_17'),
            self.RPG,
        ]
        _, *attacks = self.replay([(3, guns[0])] + [
            (4, dict(gun, melee_cooldown_ms=200)) for gun in guns
        ])
        for gun, rows in zip(guns, attacks):
            with self.subTest(gun=gun):
                clip = 'tac:melee:' + gun['type']
                self.assertTrue(any(row['controllers']['coded']['player.fire']['animation'] == clip
                                    and row['pose']['sword']['scale'] == [1, 1, 1] for row in rows))
