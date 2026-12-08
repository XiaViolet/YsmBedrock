"""Exercise the same in-game UI state, authored routes and selection backend."""
import json
import hashlib
import pathlib
import struct
import subprocess
import tempfile
import unittest
import zipfile
import zlib
from test_import import EXE, PROJECT, SAMPLE
import test_model_library as library_tests
from test_model_textures import png
from ui_replay import ICONS, screen_point


def run(mode, value):
    result = subprocess.run([str(EXE), mode, json.dumps(value, ensure_ascii=False)],
                            cwd=PROJECT, capture_output=True, encoding='utf-8', timeout=20)
    if result.returncode:
        raise AssertionError(result.stderr)
    return json.loads(result.stdout)


def rig_fixture(root, mesh=False, hidden=False, translucent=False):
    root.mkdir(exist_ok=True)
    bone = dict(name='root')
    if mesh:
        points, uvs, polys = [], [[0,0],[1,0],[0,1]], []
        for i in range(15000):
            x, y, z = (i % 100) * .12 - 6, (i // 100) * .13, (i % 17) * .02
            j = len(points)
            points.extend([[x,y,z],[x+.14,y+.18,z+.04],[x+.16,y,z]])
            polys.append([[j,0,0],[j+1,0,1],[j+2,0,2]])
        bone['poly_mesh'] = dict(normalized_uvs=True, positions=points, normals=[[0,0,1]], uvs=uvs, polys=polys)
    else:
        bone['cubes'] = [dict(origin=[i%40*.3-6, (i//40)*.32, i%7*.15],size=[.34,.38,.45],uv=[0,0])
                         for i in range(2400)]
    geo = {'minecraft:geometry':[dict(description=dict(texture_width=2,texture_height=2),bones=[bone])]}
    manifest = dict(spec=2, properties=dict(preview_animation='idle'), files=dict(player=dict(
        model=dict(main='geo.json',arm='geo.json'), animation=dict(main='anim.json'),texture=['skin.png'])))
    anim = dict(loop='hold_on_last_frame' if translucent else True,animation_length=1,bones=dict(root=dict(
        scale=0 if hidden else [1,.9,1.2], rotation={'0':[0,-30,0],'1':[0,85,0]})))
    for name, doc in [('geo.json',geo),('ysm.json',manifest),('anim.json',dict(animations=dict(idle=anim)))]:
        (root/name).write_text(json.dumps(doc))
    (root/'skin.png').write_bytes(png(rgba=(220,80,40,160 if translucent else 255)))
    return root


class UiTests(unittest.TestCase):
    def test_wearer_form_snapshot_restores_face_scalars_without_rerunning_labels(self):
        forms = [dict(type="radio", value="v.pants_change8", labels={"smile": "v.pants_change8=4;v.t8=6;v.roaming.other=9"}),
                 dict(type="checkbox", value="v.sld")]
        description = dict(properties=dict(extra_animation_buttons=[dict(id="face",config_forms=forms)]))
        owner = run("--ui-bindings",dict(descriptor=description,events=[
            dict(op="action",route="face/0",label=0),dict(op="action",route="face/1",value=1)]))[-1]
        self.assertEqual(owner["form_snapshot"],{"variable.pants_change8":4,"variable.t8":6,"variable.sld":1})
        snapshot = dict(owner["form_snapshot"], **{"variable.unrelated":123,"variable.roaming.other":123})
        observer = run("--ui-bindings",dict(descriptor=description,events=[dict(form_snapshot=snapshot)]))[0]
        self.assertEqual(observer["form_snapshot"],owner["form_snapshot"])
        self.assertEqual(observer["values"],owner["values"])
        self.assertEqual(observer["roaming"],{})

    def session(self, events, **data):
        data.setdefault('source', 'model.zip')
        data.setdefault('locale', 'zh_CN')
        return run('--ui-session', dict(generation=1, events=events, **data))

    def click(self, events, label, **data):
        frame = self.session(events, **data)[-1]
        target = next((t for t in reversed(frame['text']) if t['text'] == label), None)
        self.assertIsNotNone(target, f"Missing control {label!r} on page {frame['page']}")
        return events + [dict(op='mouse', button=1, value=1,
                              x=target['x'] + (target['w']/2 if target['centered'] else 2),
                              y=target['y']+target['h']/2)]

    def icon(self, events, name, **data):
        x, y = screen_point(*ICONS[name], data.get('width', 640), data.get('height', 360))
        return events + [dict(op='mouse', button=1, value=1, x=x, y=y)]

    def other_settings(self, events, **data):
        events = self.icon(events, 'settings', **data)
        return self.click(events, 'Other Settings' if data.get('locale') == 'en_us' else '其他设置', **data)

    def test_author_language_applies_to_open_catalog_wheel_and_form(self):
        with tempfile.TemporaryDirectory() as folder:
            root = pathlib.Path(folder)
            pack = root / 'language.zip'
            geometry = {'minecraft:geometry': [{'description': {'texture_width': 2, 'texture_height': 2},
                                                'bones': [{'name': 'root'}]}]}
            form_key = 'properties.extra_animation_buttons.appearance.config_forms.0'
            manifest = dict(spec=2, metadata=dict(name='Base model', tips='Base tip', authors=[dict(name='Base author')]),
                            properties=dict(extra_animation={'config': '#appearance'}, extra_animation_buttons=[dict(
                                id='appearance', name='Base settings', config_forms=[dict(type='radio', title='Base title',
                                    description='Base description', value='v.choice', labels={'Base option': 'v.choice=0;'})])]),
                            files=dict(player=dict(model=dict(main='main.json', arm='arm.json'), texture=['skin.png']),
                                       language_path='/local/words/'))
            english = {'metadata.name': 'English model', 'metadata.tips': 'English tip',
                       'metadata.authors.0.name': 'EN author', 'properties.extra_animation.config': 'English wheel',
                       'files.player.texture.skin': 'English skin', f'{form_key}.title': 'English title',
                       f'{form_key}.description': 'English description', f'{form_key}.labels.0': 'English option'}
            french = {'metadata.name': 'French model', 'metadata.tips': 42,
                      'properties.extra_animation.config': 'French wheel', 'properties.extra_animation.config.desc': 'French note',
                      'files.player.texture.skin': 'French skin', f'{form_key}.title': 'French title',
                      f'{form_key}.labels.0': 'French option'}
            with zipfile.ZipFile(pack, 'w') as archive:
                for name, document in {'ysm.json': manifest, 'main.json': geometry, 'arm.json': geometry,
                        'local/words/en_us.json': english, 'local/words/fr_fr.JSON': french,
                        'local/words/pt_br.json': {}, 'local/words/nested/fr_fr.json': {'metadata.name': 'Wrong nested locale'},
                        'lang/zh_cn.json': {'metadata.name': 'Wrong default folder'}}.items():
                    archive.writestr(f'wrapper/{name}', json.dumps(document))
                archive.writestr('wrapper/skin.png', library_tests.png())
            built = subprocess.run([str(EXE), '--model-library', str(root), str(root / 'selection.json'),
                                    json.dumps({'actions': ['initial']})], capture_output=True, encoding='utf-8', timeout=20, check=True)
            catalog = json.loads(built.stdout)['frames'][0]['attempt']['catalog']
            self.assertEqual(set(catalog[0]['languages']), {'en_us', 'fr_fr', 'pt_br', 'nested/fr_fr'})
            data = dict(pack=str(pack), locale='fr-FR', width=960, height=540, catalog=catalog)
            def labels(frame):
                return {line['text'] for line in frame['text']}
            open_menu = [dict(op='open')]
            frames = self.session(open_menu + [dict(op='update', locale='zh_CN'), dict(op='update', locale='pt_BR')], **data)
            self.assertTrue({'French', 'model'} <= labels(frames[0]))
            for frame in frames[1:]:
                self.assertTrue({'English', 'model'} <= labels(frame))
            details = self.icon(open_menu, 'info', **data)
            for frame in self.session(details + [dict(op='update', locale='pt_BR')], **data)[-2:]:
                self.assertTrue({'EN author', 'English tip'} <= labels(frame))
            search = self.click(open_menu, 'Search models...', **data)
            query = dict(op='key', key=86, control=True, text='French model')
            filtered = self.session(search + [query, dict(op='update', locale='en_US')], **data)
            self.assertIn('model', labels(filtered[-2]))
            self.assertNotIn('model', labels(filtered[-1]))
            textures = self.icon(open_menu, 'textures', **data)
            self.assertTrue({'French', 'skin'} <= labels(self.session(textures, **data)[-1]))
            wheel = [dict(op='open', wheel=True)]
            self.assertTrue({'French', 'wheel'} <= labels(self.session(wheel, **data)[-1]))
            # The wheel caption is wrapped. Hover inside the first outer sector.
            wx, wy = screen_point(453, 288, data['width'], data['height'])
            with self.subTest(control='wheel description'):
                hovered = self.session(wheel + [dict(op='mouse', x=wx, y=wy)], **data)[-1]
                self.assertIn('French note', labels(hovered))
            forms = self.click(wheel, '⚙', **data)
            frames = self.session(forms + [dict(op='update', locale='en_US')], **data)
            for frame, title, option in [(frames[-2], 'French title', 'French option'),
                                         (frames[-1], 'English title', 'English option')]:
                with self.subTest(option=option):
                    self.assertIn(title, labels(frame))
                    self.assertIn(option, labels(frame))
            title = next(t for t in frames[-2]['text'] if t['text'] == 'French title')
            hover = dict(op='mouse', x=title['x']+title['w']/2, y=title['y']+2)
            with self.subTest(control='form description'):
                self.assertIn('English description', labels(self.session(forms + [hover], **data)[-1]))
            chosen = self.click(forms, 'French option', **data)
            self.assertEqual(self.session(chosen, **data)[-1]['commands'],
                             [dict(kind='form', key='appearance/0', value=0, label=0, generation=1)])

    def test_english_ui_and_imported_emotes_preserve_internal_ids(self):
        descriptor = {'properties': {'extra_animation': {'extra0': '招手', 'extra1': '跳舞', 'extra2': '自定义未翻译'} }}
        data = dict(locale='en_US', descriptor=descriptor, clips=['extra0','extra1','extra2'], paint=True, width=960, height=540)
        wheel = [dict(op='open', wheel=True)]
        frames = self.session(wheel + [dict(op='update', locale='zh_CN'), dict(op='update', locale='en_US'), dict(op='key', key=49)], **data)
        labels = lambda frame: {item['text'] for item in frame['text']}
        self.assertTrue({'Path: root', 'Wave', 'Dance', 'Emote 3'} <= labels(frames[0]))
        self.assertIn('招手', labels(frames[1]))
        self.assertIn('Wave', labels(frames[2]))
        self.assertEqual(frames[-1]['commands'][0]['key'], 'extra0')
        preview = self.icon([dict(op='open')], 'textures', **data)
        # The Java preview list uses gui.yes_steve_model.texture.button.<clip> for its labels.
        language = {f'gui.yes_steve_model.texture.button.{clip}': caption
                    for clip, caption in zip(data['clips'], ('Wave', 'Dance', 'Emote 3'))}
        self.assertTrue({'Wave','Dance','Emote 3'} <= labels(self.session(preview, language=language, **data)[-1]))

    def test_original_shortcuts_have_edge_detection(self):
        events = [dict(key=18, down=True), dict(key=89, down=True), dict(key=89, down=True),
                  dict(key=89, down=False), dict(key=18, down=False), dict(key=90, down=True)]
        self.assertEqual(run('--input-events', events), ['none', 'model_menu', 'none', 'none', 'none', 'roulette'])

    def test_preview_drag_pan_zoom_and_reset_stay_inside_model_menu(self):
        data = dict(paint=True, width=960, height=540)
        events = self.icon([dict(op='open')], 'textures', **data)
        rect = self.session(events, **data)[-1]['preview']
        x, y = rect['x'] + rect['w']/2, rect['y'] + rect['h']/2
        def mouse(button, value, dx=0, dy=0):
            return dict(op='mouse', button=button, value=value, x=x+dx, y=y+dy)
        events += [mouse(1, 1), mouse(0, 0, 30, -20), mouse(1, 0, 30, -20),
                   mouse(2, 1), mouse(0, 0, 20, 20), mouse(2, 0, 20, 20), mouse(4, 1)]
        before = self.session(events, **data)[-1]
        self.assertAlmostEqual(before['preview_camera'][0], 60, delta=.0001)
        self.assertAlmostEqual(before['preview_camera'][1], 13, delta=.0001)
        self.assertGreater(before['preview_camera'][2], 1)
        self.assertTrue(all(v > 0 for v in before['preview_camera'][3:]))
        self.assertEqual([(c['kind'], c['key']) for c in before['commands']], [('setting', 'hud_preview_zoom')])
        after = self.session(self.icon(events, 'reset_preview', **data), **data)[-1]
        self.assertEqual(after['preview_camera'], [15, -7, 1, 0, 0])

    def test_wheel_category_return_and_play_use_declared_order(self):
        descriptor = {'properties': {'extra_animation': {'#dance': '舞蹈'},
                      'extra_animation_classify': [{'id': 'dance', 'extra_animation':
                                                  {'hello': '招手', '#return': '返回'}}]}}
        frames = self.session([dict(op='open', wheel=True), dict(op='key', key=49),
                               dict(op='key', key=50), dict(op='key', key=49), dict(op='key', key=49)],
                              descriptor=descriptor)
        self.assertEqual([f['category'] for f in frames[:4]], ['', 'dance', '', 'dance'])
        self.assertFalse(frames[-1]['open'])
        self.assertEqual(frames[-1]['commands'], [dict(kind='extra', key='hello', value=0, label=-1, generation=1)])

    def test_live_decoration_keeps_wheel_and_play_closes_it(self):
        data=dict(enabled=True, paint=True, clips=['both','dance'],
                  browsing={'source':'unworn.zip','name':'Unworn','clips':[]},
                  descriptor={'properties':{'extra_animation':{'both':'#hat','dance':'Dance'},
                  'extra_animation_buttons':[{'id':'hat','name':'Hat','config_forms':[
                      {'type':'checkbox','title':'Ribbon','value':'v.roaming.ribbon'}]}]}})
        wheel=[dict(op='open',wheel=True)]
        form=self.click(wheel,'⚙',**data)
        change=self.click(form,'Ribbon',**data)
        played=self.session(change+[dict(op='key',key=49)],**data)[-1]
        self.assertFalse(played['open'])
        self.assertEqual([(c['kind'], c['key']) for c in played['commands']], [('extra','both')])
        frames=self.session(change+[dict(op='key',key=50)],**data)
        for frame in frames[:-1]:
            self.assertTrue(frame['live_player_preview'] and frame['open'])
            self.assertFalse(frame['candidate_preview'])
            shapes=[p['polygon'] for p in frame['paint'] if 'polygon' in p]
            # Two occupied slots and one extra inner ring for the configurable action.
            self.assertEqual(len(shapes),3)
            self.assertLess(frame['preview']['x']+frame['preview']['w'],min(x for pts in shapes for x,y in pts))
        self.assertEqual([c['key'] for c in frames[-2]['commands']],['hat/0'])
        self.assertFalse(frames[-1]['open'])
        self.assertEqual([c['key'] for c in frames[-1]['commands']],['dance'])
        self.assertEqual(self.session(wheel+[dict(op='key',key=49)],**data)[-1]['commands'][0]['key'],'both')
        a,b=shapes[0],shapes[2]
        mid=len(a)//2
        gap=[sum(p[i] for p in [a[mid-1],a[mid],b[0],b[-1]])/4 for i in (0,1)]
        blank=self.session(wheel+[dict(op='mouse',button=1,value=1,x=gap[0],y=gap[1])],**data)[-1]
        self.assertTrue(blank['open'])
        self.assertEqual(blank['commands'],[])

    def test_wheel_portrait_is_larger_and_clear_of_clickable_sectors(self):
        for width,height,hotbar in ((640,360,330),(480,640,610),(1280,480,455)):
            descriptor = {'properties': {'extra_animation': {str(i): str(i) for i in range(8)}}}
            frame=self.session([dict(op='open',wheel=True)],enabled=True,paint=True,width=width,height=height,
                               hotbar_top=hotbar,descriptor=descriptor)[-1]
            rect=frame['preview']
            scale=min(width/952,min(hotbar,height-24)/568)
            self.assertGreaterEqual(min(rect['w'],rect['h']),250*scale)
            self.assertGreaterEqual(rect['x'],0)
            self.assertLess(rect['x']+rect['w'],min(x for p in frame['paint'] if 'polygon' in p for x,y in p['polygon']))
            self.assertLess(rect['y']+rect['h'],hotbar)

    def test_portrait_rate_is_adjustable_with_hud_hidden(self):
        data=dict(width=920,height=540,paint=True)
        settings=self.click(self.icon([dict(op='open')], 'settings', **data), '纸娃娃设置', **data)
        frame=self.session(settings,**data)[-1]
        hint=next((t for t in frame['text'] if t['text']=='纸娃娃帧率  60'), None)
        self.assertIsNotNone(hint, 'Missing frame rate control on HUD avatar settings')
        track=next(p for p in frame['paint'] if p['w']>100 and p['h']==18
                   and p['x']<=hint['x'] and p['y']<=hint['y']<p['y']+p['h'])
        for fraction,rate in ((0,5),(10/55,15),(25/55,30),(.999,60)):
            clicked=dict(op='mouse',button=1,value=1,x=track['x']+fraction*track['w'],y=track['y']+1)
            # Start below the maximum when checking the transition back to 60.
            steps = list(settings)
            if rate == 60:
                steps.extend([clicked | {'x':track['x']}, clicked | {'x':track['x'],'value':0}])
            self.assertEqual(self.session(steps+[clicked],**data)[-1]['commands'],
                             [dict(kind='setting',key='hud_fps',value=rate,label=-1,generation=1)])

    def test_portrait_cadence_60_fps_and_no_catchup_burst(self):
        for game_rate in (60,120,144):
            times=[i/game_rate for i in range(game_rate*2)]
            for fps in (5,15,30,60,100):
                result=run('--portrait-cadence',dict(times=times,fps=fps))
                self.assertEqual(len(result),2*min(fps,60))
        self.assertEqual(run('--portrait-cadence',dict(times=[0,.001,2,2.001,2.016,2.017])),[0,2,2.017])

    def test_single_wheel_page_preserves_the_open_decoration_editor(self):
        data = dict(width=952, height=568, descriptor={'properties': {
            'extra_animation': {'extra': '#face'}, 'extra_animation_buttons': [
                {'id': 'face', 'name': 'Face', 'config_forms': [
                    {'type': 'checkbox', 'title': 'Ribbon', 'value': 'v.roaming.ribbon'}]}]}})
        events = self.click([dict(op='open', wheel=True)], '⚙', **data)
        for label in ['>', '<']:
            events = self.click(events, label, **data)
        for frame in self.session(events, **data)[1:]:
            self.assertIn('Ribbon', [t['text'] for t in frame['text']])
            self.assertEqual(frame['wheel_page'], 0)

    def test_ninth_wheel_entry_and_empty_slots(self):
        descriptor = {'properties': {'extra_animation': {f'dance{i}': str(i) for i in range(9)}}}
        frames = self.session([dict(op='open', wheel=True), dict(op='key', key=34),
                               dict(op='key', key=56), dict(op='key', key=49)], descriptor=descriptor)
        self.assertEqual(frames[1]['wheel_page'], 1)
        self.assertTrue(frames[2]['open'])
        self.assertEqual(frames[-1]['commands'][0]['key'], 'dance8')

    def test_generation_change_clears_old_category(self):
        descriptor = {'properties': {'extra_animation': {'#x': 'x'},
                      'extra_animation_classify': [{'id': 'x', 'extra_animation': {'a': 'A'}}]}}
        frames = self.session([dict(op='open', wheel=True), dict(op='key', key=49),
                               dict(op='update', generation=2), dict(op='key', key=49)], descriptor=descriptor)
        self.assertEqual(frames[2]['category'], '')
        self.assertEqual(frames[3]['category'], 'x')

    def test_chinese_search_can_be_pasted_and_backspace_removes_one_character(self):
        data = dict(catalog=[dict(source='绘梨衣.zip'), dict(source='大肥鱼.zip')])
        events = self.click([dict(op='open')], '搜索模型……', **data)
        events += [dict(op='key', key=86, control=True, text='绘梨衣'), dict(op='key', key=8)]
        frames = self.session(events, **data)
        self.assertEqual(frames[-1]['search'], '绘梨')
        labels = [t['text'] for t in frames[-1]['text']]
        self.assertIn('绘梨衣', labels)
        self.assertNotIn('大肥鱼', labels)

    def test_hovered_model_name_stays_on_card_and_out_of_import_footer(self):
        data = dict(catalog=[dict(source='黄鱼.ysm', name='黄色大肥鱼')])
        opened = [dict(op='open')]
        before = self.session(opened, **data)[-1]
        cards = [t for t in before['text'] if t['text'] == '黄色大肥鱼']
        shadow, card = cards
        self.assertGreater(shadow['x'], card['x'])
        hover = dict(op='mouse', x=card['x'] + 4, y=card['y'] + 2)
        after = self.session(opened + [hover], **data)[-1]
        # The tooltip repeats the model name. The centered card caption and its shadow stay put.
        self.assertEqual([t for t in after['text'] if t['text'] == '黄色大肥鱼' and t['centered']], cards)
        self.assertTrue(any(t['text'] == '黄色大肥鱼' and not t['centered'] for t in after['text']))
        footer = next(t for t in after['text'] if t['text'] == '前一页')
        self.assertLess(card['y'] + card['h'], footer['y'])

    def test_catalog_click_addresses_that_exact_source(self):
        data = dict(catalog=[dict(source='same', name='目录'), dict(source='same.zip', name='压缩包')])
        events = self.click([dict(op='open')], '压缩包', **data)
        command, = self.session(events, **data)[-1]['commands']
        self.assertEqual((command['kind'], command['key']), ('browse', 'same.zip'))

    def test_candidate_has_private_actions_and_only_wear_selects_for_world(self):
        data = dict(enabled=True, clips=['worn_only'], browsing=dict(source='候选.zip', name='候选',
                    animation='greet', clips=['greet', 'dance']), width=960, height=540, paint=True)
        data['catalog'] = [dict(source='候选.zip', name='候选')]
        opened = self.click([dict(op='open')], '候选', **data)
        frame = self.session(opened, **data)[-1]
        self.assertTrue(frame['candidate_preview'] and frame['animate_preview'])
        self.assertEqual(frame['preview_clip'], 'idle')
        self.assertEqual(frame['source'], 'model.zip')
        worn = self.session(self.click(opened, '使用此模型', **data), **data)[-1]
        self.assertEqual([(c['kind'], c['key']) for c in worn['commands']], [('wear', '候选.zip')])
        loading = self.session(opened + [dict(op='update', browse_loading='another.zip')], **data)[-1]
        self.assertNotIn('preview', loading)
        self.assertNotIn('使用此模型', {t['text'] for t in loading['text']})
        actions = self.icon(opened, 'textures', **data)
        self.assertNotIn('worn_only', {t['text'] for t in self.session(actions, **data)[-1]['text']})
        selected = self.click(actions, 'dance', **data)
        frame = self.session(selected, **data)[-1]
        self.assertEqual(frame['preview_clip'], 'dance')
        self.assertEqual(frame['commands'], [])
        # The large catalog portrait follows the pointer in idle, even after an action audition.
        auto = self.session(self.click(selected, '返回', **data), **data)[-1]
        self.assertEqual((auto['commands'], auto['preview_clip']), ([], 'idle'))
        unrelated = self.session(self.icon(self.click(selected, '返回', **data), 'info', **data), **data)[-1]
        self.assertFalse(unrelated['candidate_preview'])
        self.assertEqual(unrelated['preview_clip'], '')

    def test_import_actions_are_available_in_an_empty_catalog(self):
        data = dict(source='', enabled=False, catalog=[])
        opened = [dict(op='open')]
        folder = self.icon(opened, 'folder', **data)
        for label, kind in [('打开文件夹', 'open_models_folder'), ('重载模型库', 'reload')]:
            frame = self.session(self.click(folder, label, **data), **data)[-1]
            self.assertEqual([(c['kind'], c['key']) for c in frame['commands']], [(kind, '')])
        settings = self.other_settings(opened, **data)
        for label, kind in [('导入模型文件', 'import_file'), ('选择源文件夹', 'import_folder')]:
            with self.subTest(kind=kind):
                frame = self.session(self.click(settings, label, **data), **data)[-1]
                self.assertEqual([c['kind'] for c in frame['commands']], [kind])

    def test_footer_clears_the_live_hotbar_across_gui_scales(self):
        for w,h,top in [(512,288,264),(320,180,149),(960,540,501),(480,640,-1)]:
            args = dict(width=w,height=h,hotbar_top=top)
            frame = self.session(self.icon([dict(op='open')],'textures',**args),**args)[-1]
            keys = [t for t in frame['text'] if t['text'] in {'<','>','1/1'}]
            # The left list and right card grid each have two arrows and a page count.
            for label in ('<', '>', '1/1'):
                positions = [k['x'] for k in keys if k['text'] == label]
                self.assertTrue(positions)
                self.assertGreater(max(positions)-min(positions), 100*min(w/920,h/540,1))
            for key in keys:
                self.assertLess(key['y']+key['h'], min(h-24,top) if top>0 else h-24)

    def test_native_menu_mesh_moves_with_the_authored_walk(self):
        options = json.dumps(dict(clip='walk', times=[.12, .45]))
        result = subprocess.run([str(EXE), '--preview-mesh', str(SAMPLE), options],
                                capture_output=True, encoding='utf-8', check=True, timeout=30)
        frames = json.loads(result.stdout)
        self.assertTrue(all(f['valid'] for f in frames))
        self.assertNotEqual(frames[0]['sha256'], frames[1]['sha256'])

    def test_form_only_button_does_not_require_a_fake_animation_clip(self):
        data = dict(descriptor={'properties': {'extra_animation': {'extra': '#appearance'},
                    'extra_animation_buttons': [{'id': 'appearance', 'name': '外观', 'config_forms':
                    [{'type': 'checkbox', 'title': '帽子', 'value': 'v.roaming.hat'}]}]}})
        events = self.click([dict(op='open', wheel=True)], '⚙', **data)
        events = self.click(events, '帽子', **data)
        frame = self.session(events, **data)[-1]
        self.assertEqual(frame['commands'], [dict(kind='form', key='appearance/0', value=1, label=-1, generation=1)])
        by_key = [dict(op='open', wheel=True), dict(op='key', key=49)]
        frame = self.session(self.click(by_key, '帽子', **data), **data)[-1]
        self.assertEqual(frame['commands'], [dict(kind='form', key='appearance/0', value=1, label=-1, generation=1)])

    def test_checkbox_scroll_keeps_author_routes(self):
        forms = [dict(type='checkbox', title=f'配件{i}', description=f'说明{i}', value=f'v.c{i}') for i in range(16)]
        forms += [dict(type='range', title='大小', value='v.size'),
                  dict(type='checkbox', title='末项', value='v.last')]
        data = dict(descriptor={'properties': {'extra_animation': {'extra': '#appearance'},
                    'extra_animation_buttons': [dict(id='appearance', config_forms=forms)]}})
        events = self.click([dict(op='open', wheel=True)], '⚙', **data)
        before = self.session(events, **data)[-1]
        self.assertIn('配件0', {t['text'] for t in before['text']})
        self.assertNotIn('末项', {t['text'] for t in before['text']})
        for _ in range(2):
            events = self.click(events, '↓', **data)
        bottom = self.session(events, **data)[-1]
        self.assertGreater(bottom['wheel_config_scroll'], 0)
        self.assertNotIn('配件0', {t['text'] for t in bottom['text']})
        self.assertIn('末项', {t['text'] for t in bottom['text']})
        chosen = self.session(self.click(events, '配件15', **data), **data)[-1]
        self.assertEqual([c['key'] for c in chosen['commands']], ['appearance/15'])
        back = self.session(self.click(events, '↑', **data), **data)[-1]
        self.assertLess(back['wheel_config_scroll'], bottom['wheel_config_scroll'])
        self.assertIn('说明15', {t['text'] for t in chosen['text']})

    def test_open_model_menu_locks_movement_but_unlocked_wheel_does_not(self):
        self.assertTrue(self.session([dict(op='open')])[-1]['blocks_movement'])
        self.assertFalse(self.session([dict(op='open', wheel=True)])[-1]['blocks_movement'])

    def test_action_lock_changes_playback_setting_without_freezing_wheel_navigation(self):
        start=[dict(op='open',wheel=True)]
        events=self.click(start,'锁定：关')
        frame=self.session(events)[-1]
        self.assertTrue(frame['open'])
        self.assertFalse(frame['blocks_movement'])
        self.assertEqual([(c['key'],c['value']) for c in frame['commands']],[('movement_lock',1)])
        unlocked=self.session(self.click(events,'锁定：开'))[-1]
        self.assertEqual(unlocked['commands'][0]['value'],0)

    def test_config_routes_write_declared_roaming_and_quantize_ranges(self):
        descriptor = {'properties': {'extra_animation_buttons': [{'id': 'appearance', 'config_forms': [
            dict(type='checkbox', value='v.roaming.hat'),
            dict(type='range', value='v.roaming.size', min=.1, max=2, step=.1),
            dict(type='radio', value='v.face', labels={'正常': 'v.face=0;', '笑': 'v.face=1;'})]}]}}
        frames = run('--ui-bindings', dict(descriptor=descriptor, events=[dict(op='observe'),
            dict(op='action', route='appearance/0', value=1),
            dict(op='action', route='appearance/1', value=8),
            dict(op='action', route='appearance/2', label=1),
            dict(op='action', route='appearance/9', value=1)]))
        self.assertEqual(frames[1]['values']['appearance/0'], 1)
        self.assertEqual(frames[2]['values']['appearance/1'], 2)
        self.assertEqual(frames[3]['values']['appearance/2'], 1)
        self.assertEqual(frames[3]['roaming'], {'hat': 1.0, 'size': 2.0})
        self.assertFalse(frames[4]['changed'])
        self.assertEqual(frames[-1]['failures'], 0)

    def test_action_only_radio_runs_its_authored_label(self):
        descriptor = {'properties': {'extra_animation_buttons': [{'id': 'commands', 'config_forms': [
            dict(type='radio', value='', labels={'A': 'v.roaming.counter=v.roaming.counter+1;'})]}]}}
        frames = run('--ui-bindings', dict(descriptor=descriptor, events=[dict(op='action', route='commands/0', label=0)]))
        self.assertEqual(frames[0]['roaming']['counter'], 1)

    def test_radio_with_constant_or_computed_value_only_executes_label(self):
        forms = [dict(type='radio', value=value, labels={'切换': 'v.roaming.face=2;'}) for value in ('0', 'v.roaming.face+1')]
        descriptor = {'properties': {'extra_animation_buttons': [dict(id='face', config_forms=forms)]}}
        frames = run('--ui-bindings', dict(descriptor=descriptor, events=[
            dict(op='observe'), dict(op='action', route='face/0', label=0),
            dict(op='action', route='face/1', value=42)]))
        self.assertEqual(frames[1]['values'], {'face/0': 0, 'face/1': 3})
        self.assertEqual(frames[1]['roaming'], {'face': 2})
        self.assertFalse(frames[2]['changed'])

    def test_observation_cannot_increment_live_variables(self):
        descriptor = {'properties': {'extra_animation_buttons': [{'id': 'commands', 'config_forms': [
            dict(type='radio', value='v.n', labels={'A': 'v.n=v.n+1;'})]}]}}
        frames = run('--ui-bindings', dict(descriptor=descriptor, events=[dict(op='action', route='commands/0', label=0),
                                                                 dict(op='observe'), dict(op='observe')]))
        self.assertEqual([f['values']['commands/0'] for f in frames], [1, 1, 1])

    def test_continuous_and_fixed_author_ranges_are_valid(self):
        descriptor = {'properties': {'extra_animation_buttons': [{'id': 'face', 'config_forms': [
            dict(type='range', value='v.roaming.scale', min=0, max=1, step=0),
            dict(type='range', value='v.roaming.fixed', min=0, max=0, step=0)]}]}}
        frames = run('--ui-bindings', dict(descriptor=descriptor, events=[
            dict(op='action', route='face/0', value=.375), dict(op='action', route='face/1', value=20)]))
        self.assertEqual(frames[0]['values']['face/0'], .375)
        self.assertEqual(frames[1]['values']['face/1'], 0)
        self.assertEqual(frames[-1]['failures'], 0)

    def test_keyboard_can_change_pages_and_exit(self):
        frames = self.session([dict(op='open'), dict(op='key', key=9), dict(op='key', key=9),
                               dict(op='key', key=13), dict(op='key', key=27), dict(op='key', key=27)])
        self.assertEqual(frames[3]['page'], 3)  # The Info icon follows the search field.
        self.assertEqual(frames[4]['page'], 1)
        self.assertFalse(frames[5]['open'])

    def test_switching_pages_ends_search_input(self):
        events = self.click([dict(op='open')], '搜索模型……')
        events = self.icon(events, 'settings')
        frame = self.session(events + [dict(op='key', key=65, text='a')])[-1]
        self.assertEqual(frame['search'], '')

    def test_keyboard_can_leave_settings_switch_with_tab(self):
        events = self.icon([dict(op='open')], 'settings')
        events = self.click(events, '是否显示轮盘动画播放信息')
        frame = self.session(events + [dict(op='key', key=9), dict(op='key', key=13)])[-1]
        self.assertEqual(frame['commands'][0]['key'], 'disable_self_hands')

    def test_button_without_coordinates_uses_last_window_motion_at_all_gui_scales(self):
        for gui_w, gui_h, pixel_w, pixel_h in [(640,360,2560,1440),(320,180,2560,1440),(960,540,1920,1080)]:
            data = dict(width=gui_w, height=gui_h)
            x, y = screen_point(*ICONS['settings'], gui_w, gui_h)
            px, py = x*pixel_w/gui_w, y*pixel_h/gui_h
            base=dict(op='window_mouse',client_width=pixel_w,client_height=pixel_h)
            frames=self.session([dict(op='open'),dict(base,button=0,x=px,y=py),
                                 dict(base,button=1,value=1,x=0,y=0)],**data)
            self.assertEqual(frames[-1]['page'],4)

    def test_window_cursor_overrides_unusable_button_event(self):
        x, y = screen_point(*ICONS['textures'])
        frames=self.session([dict(op='open'),dict(op='window_mouse',button=1,value=1,x=0,y=0,
                            window_x=x*4,window_y=y*4,
                            client_width=2560,client_height=1440)])
        self.assertEqual(frames[-1]['page'],2)

    def test_dragging_continuous_slider_emits_the_authored_route(self):
        data=dict(width=920,height=540,paint=True,descriptor={'properties':{'extra_animation':{'extra':'#face'},
                  'extra_animation_buttons':[{'id':'face','name':'脸部选项','config_forms':[
                      dict(type='range',value='v.roaming.size',min=0,max=1,step=0)]}]}})
        events=self.click([dict(op='open',wheel=True)], '⚙', **data)
        # Java's right column starts 125 px right and 46 px above the wheel center.
        track=dict(x=390+125, y=262-46, w=115)
        events += [dict(op='mouse',button=1,value=1,x=track['x']+track['w']*.375,y=track['y']+1),
                   dict(op='mouse',button=0,x=track['x']+track['w']*.625,y=track['y']+1),
                   dict(op='mouse',button=1,value=0,x=track['x']+track['w']*.625,y=track['y']+1)]
        frames=self.session(events,**data)
        writes=[c for f in frames for c in f['commands'] if c['kind']=='form']
        self.assertEqual(writes[-1]['key'],'face/0')
        self.assertAlmostEqual(writes[-1]['value'],.625,places=5)

    def test_preview_pages_and_texture_selection_are_independent(self):
        clips = [f'clip{i:02}' for i in range(14)]
        data = dict(width=920, height=540, textures=['a','b','c','d','e','f'], texture='b', clips=clips)
        preview = self.icon([dict(op='open')], 'textures', **data)
        def press(x, y):
            return dict(op='mouse', button=1, value=1, x=x, y=y)
        steps = [press(642, 374), press(322, 374), press(580, 200), press(300, 185)]
        right, left, choose, play = self.session(preview + steps, **data)[-4:]
        self.assertEqual((right['texture_card_page'], right['animation_page'], right['commands']), (1, 0, []))
        self.assertEqual((left['texture_card_page'], left['animation_page'], left['commands']), (1, 1, []))
        self.assertEqual([(c['kind'], c['key']) for c in choose['commands']], [('texture','e')])
        self.assertEqual((play['preview_clip'], play['commands']), ('clip11', []))
        wheel = dict(op='mouse', button=4, value=-1)
        right, left = self.session(preview + [wheel | {'x':600,'y':210}, wheel | {'x':300,'y':210}], **data)[-2:]
        self.assertEqual((right['texture_card_page'],right['animation_page'],right['commands']), (1,0,[]))
        self.assertEqual((left['texture_card_page'],left['animation_page'],left['commands']), (1,1,[]))

    def test_candidate_texture_is_private_until_wear(self):
        data = dict(width=920, height=540, enabled=True, source='worn.zip', textures=['worn'],
                    catalog=[dict(source='other.zip',name='Other')],
                    browsing=dict(source='other.zip',name='Other',textures=['red','blue'],clips=['idle']))
        opened = self.click([dict(op='open')], 'Other', **data)
        preview = self.icon(opened, 'textures', **data)
        selected = self.click(preview, 'blue', **data)
        frame = self.session(selected, **data)[-1]
        self.assertEqual((frame['preview_texture'],frame['commands']), (1,[]))
        back = self.click(selected, '返回', **data)
        self.assertEqual(self.session(back, **data)[-1]['preview_texture'], 1)
        wear = self.session(self.click(back, '使用此模型', **data), **data)[-1]
        self.assertEqual([(c['kind'],c['key'],c['texture']) for c in wear['commands']], [('wear','other.zip','blue')])

    def test_platform_settings_and_roulette_caption(self):
        data = dict(locale='en_us', width=920, height=540, paint=True)
        settings = self.icon([dict(op='open')], 'settings', **data)
        for label in ('Disable external first person animation.', 'Use compatibility renderer'):
            clicked = self.session(self.click(settings, label, **data), **data)[-1]
            self.assertFalse(clicked['commands'])
            self.assertIn('Unavailable on Bedrock', {t['text'] for t in clicked['text']})
        frame = self.session([dict(op='open', wheel=True)], **data)[0]
        self.assertIn('Lock: Off', {t['text'] for t in frame['text']})
        self.assertFalse(any(p.get('image','').endswith('roulette.png') for p in frame['paint']))
        self.assertTrue(any(p['color'] == 0xff434242 for p in frame['paint']))

    def test_catalog_frames_hide_alternate_parts_in_real_pixels(self):
        events = [dict(time=0), dict(time=.25), dict(time=.5, hover=True),
                  dict(time=.75, hover=True, focus=True), dict(time=1), dict(time=1.15), dict(time=1.4), dict(time=1.6)]
        def measure(path, tile=False, skip_static=False):
            result = subprocess.check_output([EXE, '--catalog-frames', path,
                json.dumps(dict(tile=tile, events=events, skip_static=skip_static))], encoding='utf-8', timeout=30)
            return json.loads(result)
        def cube(name, x):
            return dict(name=name, cubes=[dict(origin=[x, 4, -2], size=[5, 9, 4], uv=[0, 0])])
        def make(path, extra, hide=True, fixed=False):
            bones = [cube('base', -2)] + ([cube('alternate', -13), cube('veil', 9)] if extra else [])
            geo = {'minecraft:geometry': [dict(description=dict(texture_width=2, texture_height=2), bones=bones)]}
            manifest = dict(spec=2, properties=dict(preview_animation='portrait', disable_preview_rotation=fixed),
                files=dict(player=dict(model=dict(main='geo.json', arm='geo.json'),
                                       animation=dict(main='animation.json'), texture=['skin.png'])))
            def clip(bones, length=1):
                return dict(loop=True, animation_length=length, bones=bones)
            poses = dict(idle=clip({}), portrait=clip(dict(base=dict(position=[1,0,0]))),
                         hover=clip(dict(base=dict(position=[3,0,0]))),
                         hover_fadeout=clip(dict(base=dict(position=[5,0,0])), .3),
                         focus=clip(dict(base=dict(position=[0,4,0]))))
            if hide:
                poses['parallel0'] = clip(dict(alternate=dict(scale=0)))
            with zipfile.ZipFile(path, 'w') as z:
                for name, doc in [('ysm.json', manifest), ('geo.json', geo), ('animation.json', dict(animations=poses))]:
                    z.writestr(name, json.dumps(doc))
                if hide:
                    z.writestr('functions/@player_init.molang', "ysm.bone_transparency('veil',0);")
                z.writestr('skin.png', png())
        with tempfile.TemporaryDirectory() as tmp:
            reference, mixed, exposed, fixed = [pathlib.Path(tmp) / (s+'.zip') for s in ('ref','mixed','exposed','fixed')]
            make(reference, False)
            make(mixed, True)
            make(exposed, True, False)
            make(fixed, False, fixed=True)
            for tile in [False, True]:
                with self.subTest(tile=tile):
                    baseline = measure(reference, tile)
                    hidden = measure(mixed, tile)
                    self.assertEqual(hidden['version'], 5)
                    self.assertEqual(hidden, baseline)
                    frames = hidden['frames']
                    self.assertTrue(all(f['pixels'] > 0 for f in frames))
                    self.assertGreater(measure(exposed, tile)['frames'][0]['pixels'], frames[0]['pixels'])
                    hashes = [f['rgba'] for f in frames]
                    cached = measure(mixed, tile, True)['frames']
                    self.assertEqual([f['rgba'] for f in cached], hashes)
                    self.assertFalse(cached[0]['reused'])
                    self.assertTrue(cached[1]['reused'])
                    self.assertFalse(cached[2]['reused'])  # Hover transition invalidates even a static pose.
                    if tile:
                        self.assertEqual(len(set(hashes)), 1)
                    else:
                        self.assertEqual(hidden['first'], hashes[0])
                        self.assertEqual(hashes[0], hashes[-1])
                        self.assertNotEqual(hashes[4], hashes[5])  # Focus releases over three ticks onto hover_fadeout.
                        self.assertEqual(len({hashes[i] for i in (1,2,3,5)}), 4)
                        self.assertEqual(hashes[3], hashes[4])  # First stop sample retains the focused pose.
                        self.assertNotEqual(measure(fixed)['first'], hidden['first'])

    def test_catalog_direct_children_flat_filters_and_pack_search(self):
        data = dict(width=920, height=540, locale='en_us', settings=dict(favorites=['pack/a.zip']),
                    catalog=[dict(source='pack/a.zip', name='Alpha'), dict(source=r'pack\b.zip', name='Beta'),
                             dict(source='pack/deep/c.zip', name='Gamma'), dict(source='root.zip', name='Root')])
        opened = [dict(op='open')]
        names = {'pack', 'deep', 'Root', 'Alpha', 'Beta', 'Gamma'}

        def labels(events):
            return names.intersection(t['text'] for t in self.session(events, **data)[-1]['text'])

        def press(x, y, button=1):
            return dict(op='mouse', x=x, y=y, button=button, value=1)

        def search(events, query):
            return events + [press(410, 165), dict(op='key', key=65, text=query)]

        self.assertEqual(labels(opened), {'pack', 'Root'})
        inside = self.click(opened, 'pack', **data)
        self.assertEqual(labels(inside), {'deep', 'Alpha', 'Beta'})
        nested = inside + [press(418, 211)]
        self.assertEqual(labels(nested), {'Gamma'})
        self.assertEqual(labels(nested + [press(655, 370, 2)]), {'deep', 'Alpha', 'Beta'})
        self.assertEqual(labels(inside + [press(368, 186)]), {'pack', 'Root'})
        self.assertEqual(labels(search(inside, 'root')), {'Root'})
        self.assertEqual(labels(search(opened, '#deep')), {'deep'})
        self.assertEqual(labels(self.click(search(opened, '#deep'), 'deep', **data)), {'Gamma'})
        self.assertEqual(labels(opened + [press(545, 165)]), {'Alpha'})
        self.assertEqual(labels(opened + [press(565, 165)]), {'Alpha', 'Beta', 'Gamma', 'Root'})
        self.assertEqual(labels(search(opened + [press(545, 165)], '#pack')), set())

    def test_pack_page_restoration_and_localized_description_search(self):
        from unittest.mock import patch
        import os
        data = dict(width=920, height=540, locale='fr_fr',
                    catalog=[dict(source=f'pack{i:02d}/m.zip', name=f'Model{i:02d}') for i in range(12)])
        press = lambda x, y: dict(op='mouse', x=x, y=y, button=1, value=1)
        with tempfile.TemporaryDirectory() as tmp, patch.dict(os.environ, YSM_CARDART_OFFLINE_ROOT=tmp):
            folder = pathlib.Path(tmp)/'pack11'
            folder.mkdir()
            (folder/'ysm-pack.json').write_text(json.dumps(dict(name='Bundle', lang={
                'fr_fr': dict(name='Paquet', description='Cheval'), 'en_us': dict(name='English')})))
            second = [dict(op='open'), press(578, 375)]
            inside = self.click(second, 'Paquet', **data)
            back = self.session(inside + [press(368, 186)], **data)[-1]
            self.assertTrue({'Paquet', 'pack10'}.issubset(t['text'] for t in back['text']))
            self.assertNotIn('pack00', [t['text'] for t in back['text']])
            search = [dict(op='open'), press(410, 165), dict(op='key', key=65, text='#cheval')]
            found = [t['text'] for t in self.session(search, **data)[-1]['text']]
            self.assertIn('Paquet', found)
            self.assertFalse(any(t.startswith(('pack', 'Model')) for t in found))

    def test_home_worker_autoplays_large_multiskin_model(self):
        builder = library_tests.ModelLibraryTests()
        builder.setUp()
        self.addCleanup(builder.doCleanups)
        folder = builder.source('large', folder=True)
        manifest = json.loads((folder/'ysm.json').read_text())
        player = manifest['files']['player']
        manifest['properties'].update(default_texture='blue', preview_animation='portrait')
        large = png(2048, 2048)
        # Thirteen unselected UVs alone exceed the former 192 MiB freeze threshold.
        for i in range(13):
            path = f'textures/variant{i}.png'
            (folder/path).write_bytes(large)
            player['texture'].append(path)
        (folder/'textures/blue.png').write_bytes(png(2048, 1024, rgba=(0,0,255,255)))
        player['texture'][1] = dict(uv='textures/blue.png', normal='textures/variant0.png', specular='textures/variant1.png')
        (folder/'unused.json').write_text(json.dumps(dict(animations=dict(arm_only=dict(loop=True)))))
        for group in ('arm', 'fp_arm', 'tac', 'slashblade', 'tlm', 'carryon'):
            player['animation'][group] = 'unused.json'
        manifest['metadata']['authors'] = [dict(name='Author', avatar='textures/red.png')]
        manifest['properties']['gui_background'] = 'textures/red.png'
        (folder/'ysm.json').write_text(json.dumps(manifest))
        geo = json.loads((folder/'main.json').read_text())
        geo['minecraft:geometry'][0]['bones'][0]['cubes'] = [dict(origin=[-2,2,-2], size=[4,12,4], uv=[0,0])]
        (folder/'main.json').write_text(json.dumps(geo))
        motion = dict(loop=True, animation_length=1, bones=dict(root=dict(position={'0':[0,0,0], '1':[16,0,0]})))
        (folder/'animation.json').write_text(json.dumps(dict(animations=dict(portrait=motion))))
        result = json.loads(subprocess.check_output([EXE, '--catalog-frames', folder,
                            json.dumps(dict(events=[], live_model=True))], encoding='utf-8', timeout=20))
        kept = result['retained']
        self.assertLess(kept.pop('actor_bytes'), len(player['texture']) * 2048 * 2048 * 4)
        self.assertEqual(kept, dict(skins=1, name='blue', rgba=1024*512*4, encoded=0, pbr=False, art=False,
                                    avatars=0, audio=0, animations=1))
        self.assertEqual(result['live_hashes'], 4)
        stats = result['card_animator']
        self.assertEqual((stats['active'], stats['failed'], stats['evictions']), (1, 0, 0))
        self.assertGreaterEqual(stats['updates'], 4)
        self.assertTrue(result['paused'])

        equipped = builder.source('equipped.zip')
        data = dict(pack=str(equipped), source=equipped.name, enabled=True, live_cards=True,
                    width=920, height=540, catalog=[dict(source=folder.name, name='Large')])
        events = [dict(op='open')] + [dict(op='wait_card_frame')] * 3
        frames = self.session(events, **data)[-3:]
        revisions = [f['card_frame_revision'] for f in frames]
        self.assertTrue(0 < revisions[0] < revisions[1] < revisions[2], revisions)

    def test_java_catalog_predicates_loop_for_every_authored_mode(self):
        builder = library_tests.ModelLibraryTests()
        builder.setUp()
        self.addCleanup(builder.doCleanups)
        folder = builder.source('tail', folder=True)
        geo = json.loads((folder/'main.json').read_text())
        geo['minecraft:geometry'][0]['bones'][0]['cubes'] = [dict(origin=[-2,2,-2], size=[4,12,4], uv=[0,0])]
        (folder/'main.json').write_text(json.dumps(geo))
        manifest = json.loads((folder/'ysm.json').read_text())
        for clip in ('portrait', 'hover', 'focus', 'idle'):
            manifest['properties']['preview_animation'] = clip if clip == 'portrait' else 'idle'
            (folder/'ysm.json').write_text(json.dumps(manifest))
            for loop in ('hold_on_last_frame', True, False, None):
                with self.subTest(clip=clip, loop=loop):
                    motion = dict(animation_length=1, bones=dict(root=dict(position={'0':[0,0,0], '1':[14,0,0]})))
                    if loop is not None:
                        motion['loop'] = loop
                    poses = {'idle': dict(loop=True), clip: motion}
                    (folder/'animation.json').write_text(json.dumps(dict(animations=poses)))
                    events = [dict(time=t, hover=clip=='hover', focus=clip=='focus') for t in (0,.25,.75,1,1.25,1.75,2.25,2.75)]
                    result = json.loads(subprocess.check_output([EXE,'--catalog-frames',folder,
                                        json.dumps(dict(events=events, skip_static=True))], encoding='utf-8'))
                    frames = result['frames']
                    self.assertNotEqual(frames[1]['rgba'], frames[2]['rgba'])
                    for first, second in [(1,4),(2,5),(1,6),(2,7)]:
                        self.assertEqual(frames[first]['rgba'], frames[second]['rgba'])
                    self.assertFalse(frames[-1]['reused'])

    def test_reentering_hover_restarts_its_timeline_and_fade_expires(self):
        builder = library_tests.ModelLibraryTests()
        builder.setUp()
        self.addCleanup(builder.doCleanups)
        folder = builder.source('repeat-hover', folder=True)
        geo = json.loads((folder / 'main.json').read_text())
        geo['minecraft:geometry'][0]['bones'][0]['cubes'] = [dict(origin=[-2,2,-2], size=[4,12,4], uv=[0,0])]
        (folder / 'main.json').write_text(json.dumps(geo))
        clips = dict(idle=dict(loop=True), hover=dict(loop=False, animation_length=1,
                     timeline={'0':'v.taps += 1;'}, bones=dict(root=dict(position=['v.taps * 2',0,0]))),
                     hover_fadeout=dict(loop=False, animation_length=.3,
                     bones=dict(root=dict(position={'0':[4,0,0],'.2':[10,0,0]}))))
        (folder / 'animation.json').write_text(json.dumps(dict(animations=clips)))
        events = [dict(time=0), dict(time=.1,hover=True), dict(time=.2,hover=True),
                  dict(time=.25,sample=False), dict(time=.3,hover=True,sample=False), dict(time=.45,hover=True),
                  dict(time=.5), dict(time=.72), dict(time=.79), dict(time=.81), dict(time=.88), dict(time=1.01), dict(time=1.25), dict(time=1.3,hover=True)]
        r = json.loads(subprocess.check_output([EXE,'--catalog-frames',folder,json.dumps(dict(events=events))]))
        idle, first, held, second, fade, tail, held_tail, released, mid, settling, after, third = [f['rgba'] for f in r['frames']]
        self.assertEqual(first, held)
        self.assertNotEqual(first, second)
        self.assertNotEqual(second, third)
        self.assertNotEqual(fade, tail)
        self.assertEqual(tail, held_tail)
        self.assertEqual(tail, released)
        self.assertNotIn(mid, (released, after))
        self.assertEqual(idle, after)

    def test_card_targets_and_antialiased_artwork(self):
        builder = library_tests.ModelLibraryTests()
        builder.setUp()
        self.addCleanup(builder.doCleanups)
        folder = builder.source('cover', folder=True)
        # Alternating opaque red and transparent blue must resolve to half-alpha red with no blue fringe.
        def chunk(tag, payload):
            return struct.pack('>I',len(payload)) + tag + payload + struct.pack('>I',zlib.crc32(tag + payload))
        header = struct.pack('>2I5B',416,720,8,6,0,0,0)
        rows = (b'\0' + bytes([255,0,0,255,0,0,255,0])*208)*720
        (folder/'cover.png').write_bytes(b'\x89PNG\r\n\x1a\n' + chunk(b'IHDR',header) +
                                         chunk(b'IDAT',zlib.compress(rows)) + chunk(b'IEND',b''))
        (folder/'banner.png').write_bytes(png(416,20))
        doc = json.loads((folder/'ysm.json').read_text())
        doc['properties'].update(gui_background='cover.png', gui_foreground='banner.png')
        (folder/'ysm.json').write_text(json.dumps(doc))
        opts = dict(events=[],inspect_artwork=True,check_card_targets=True)
        result = json.loads(subprocess.check_output([EXE,'--catalog-frames',folder,json.dumps(opts)],timeout=20))
        self.assertEqual(result['target_allocations'], [1,1])
        self.assertEqual(result['version'], 5)
        self.assertEqual(result['card_background']['size'], [208,360])
        self.assertEqual(result['card_background']['digest'], hashlib.sha256(bytes([255,0,0,128])*208*360).hexdigest())
        self.assertEqual(result['card_foreground']['size'], [208,10])

    def test_legacy_v3_artwork_properties_and_v2_cache_replacement(self):
        # Synthetic v3 container (inner version 32). Only the second author has a named avatar.
        with tempfile.TemporaryDirectory() as tmp:
            models = pathlib.Path(tmp) / 'models'
            models.mkdir()
            path = models / 'artwork.ysm'
            path.write_bytes((PROJECT / 'tests/fixtures/LegacyCardArtwork.ysm').read_bytes())
            def inspect():
                return json.loads(subprocess.check_output([EXE,'--catalog-frames',path,
                                  json.dumps(dict(events=[],inspect_artwork=True))],timeout=20))
            r = inspect()
            self.assertEqual(r['manifest']['ysm_binary_container_version'], 32)
            props = r['manifest']['properties']
            for flag in ('render_layers_first','all_cutout','disable_preview_rotation','gui_no_lighting','merge_multiline_expr'):
                self.assertIs(props[flag], True, flag)
            for index, (name, key, stem) in enumerate([('background','gui_background','gui/background'),
                    ('foreground','gui_foreground','gui/foreground'), ('thumbnail','thumbnail','gui/thumb-button'),
                    ('icon','icon','gui/thumb-icon')],3):
                self.assertTrue(props[key].startswith(stem + '.'), props[key])
                self.assertEqual(r[name]['first'], [index*24,32,48,255], name)
            self.assertEqual(r['card_background'],r['background'])  # 1x1 artwork is never enlarged.
            self.assertIsNone(r['avatars'][0])
            self.assertEqual(r['avatars'][1]['first'], [48,32,48,255])
            self.assertTrue(r['manifest']['metadata']['authors'][1]['avatar'].startswith('avatars/1.'))
            self.assertEqual(r['manifest']['export'], dict(timestamp=123456,extra='Stage 8'))
            self.assertEqual(r['manifest']['hash'],'000102030405060708090a0b0c0d0e0f')
            cache, = (models.parent / 'cache/model-load').glob('*.v3')
            contents = bytearray(cache.read_bytes())
            self.assertEqual(struct.unpack_from('<I',contents,4)[0], 3)
            struct.pack_into('<I',contents,4,2)
            cache.write_bytes(contents)
            self.assertEqual(inspect(), r)
            self.assertEqual(struct.unpack_from('<I',cache.read_bytes(),4)[0], 3)

    def test_over_budget_cards_keep_their_thumbnail_until_hover_or_focus(self):
        with tempfile.TemporaryDirectory() as tmp:
            path = rig_fixture(pathlib.Path(tmp) / 'card')
            result = json.loads(subprocess.check_output([EXE, '--catalog-frames', path,
                json.dumps(dict(events=[], test_eviction=True))], timeout=30))
        self.assertEqual(result['eviction_idle'], 1)
        self.assertTrue(result['kept_thumbnail'])
        self.assertTrue(result['hover_woke'])
        self.assertTrue(result['focus_woke'])
        self.assertTrue(result['page_woke'])

    def test_rigged_gpu_pixels_and_immutable_buffers(self):
        with tempfile.TemporaryDirectory() as tmp:
            root=pathlib.Path(tmp)
            mesh=rig_fixture(root/'poly',mesh=True,translucent=True)
            hidden=rig_fixture(root/'hidden',hidden=True)
            for path in (PROJECT/'assets/ysm-wine-fox.zip',PROJECT/'assets/ysm-magical-wine-fox.zip',mesh,hidden):
                with self.subTest(model=path.name):
                    opts=dict(events=[],compare_rig=True)
                    r=json.loads(subprocess.check_output([EXE,'--catalog-frames',path,json.dumps(opts)],timeout=40))
                    self.assertEqual((r['geometry_uploads'],r['skin_uploads']),(1,1))
                    for frame in r['comparison']+r['batch_comparison']+r['library_comparison']:
                        self.assertEqual(frame['visible']==0,path==hidden)
                        self.assertLessEqual(frame['mask_errors'],max(1,frame['visible']*.001))
                        self.assertLess(frame['mae'],1.0)

    def test_rigged_high_face_time_and_ten_card_scheduling(self):
        import shutil
        with tempfile.TemporaryDirectory() as tmp:
            root=pathlib.Path(tmp)
            cubes=rig_fixture(root/'cubes')
            mesh=rig_fixture(root/'mesh',mesh=True)
            for path in (cubes,mesh):
                r=json.loads(subprocess.check_output([EXE,'--catalog-frames',path,
                    json.dumps(dict(events=[],bench_frames=50))],timeout=30))
                self.assertLess(r['median_ms'],2.0,path)
            sources=[cubes.name]
            for i in range(1,10):
                sources.append(shutil.copytree(cubes,root/f'home{i}').name)
            opts=dict(events=[],home_sources=sources,card_rates=[60,120,8],frame_rates=[60,120],settle_ms=1600,load_while_playing=sources[:6])
            r=json.loads(subprocess.check_output([EXE,'--catalog-frames',cubes,json.dumps(opts)],timeout=40))
            regular, fast, limited = r['card_rates']
            self.assertEqual([len(row) for row in (regular, fast, limited)], [10] * 3)
            self.assertGreaterEqual(min(regular),45,regular)
            self.assertGreaterEqual(min(fast),75,fast)
            for cap, stats in zip((60, 120, 8), r['rate_diagnostics']):
                self.assertFalse(stats['frame_driven'])
                self.assertEqual(stats['target_fps'], cap)
            for sample in r['driven_rates']:
                hz, stats = sample['hz'], sample['stats']
                self.assertEqual((stats['display_refresh_hz'], stats['target_fps']), (hz, hz))
                self.assertTrue(stats['frame_driven'])
                self.assertTrue(sample['timer_resumed'])
                # Allow scheduler jitter on the test host, but never extra batches between beats.
                self.assertTrue(.95 * hz <= sample['submitted'] <= hz, sample)
                self.assertTrue(all(.95 * hz <= n <= hz for n in sample['counts']), sample)
            self.assertTrue(all(5<=f<=8 for f in limited),limited)
            self.assertEqual(r['rate_diagnostics'][0]['active'],10)
            load=r['loading_test']
            self.assertGreater(load['warm_updates'],0,load)
            self.assertTrue(1<=load['peak']<=3,load)
            self.assertEqual(load['final']['active'],7)

    def test_visible_texture_worker_animates_then_releases_page(self):
        builder = library_tests.ModelLibraryTests()
        builder.setUp()
        self.addCleanup(builder.doCleanups)
        folder = builder.source('worker', folder=True)
        geo = {'minecraft:geometry':[dict(description=dict(texture_width=2,texture_height=2),
            bones=[dict(name='root', cubes=[dict(origin=[-2,2,-2],size=[4,12,4],uv=[0,0])])])]}
        (folder/'main.json').write_text(json.dumps(geo), encoding='utf-8')
        idle = dict(loop=True,animation_length=1,bones=dict(root=dict(position={'0':[0,0,0],'.5':[8,0,0],'1':[0,0,0]})))
        (folder/'animation.json').write_text(json.dumps(dict(animations=dict(idle=idle))), encoding='utf-8')
        result = json.loads(subprocess.check_output([EXE,'--catalog-frames',folder,
            json.dumps(dict(events=[],live_tiles=True,skin_cache=True,card_rates=[60,8]))], encoding='utf-8', timeout=20))
        self.assertEqual(result['skin_uploads'], [16, 16, 18])
        regular, capped = result['card_rates']
        # Five active slots must make progress within the same second, including the non-hovered four.
        self.assertGreaterEqual(min(regular), 8, regular)
        self.assertGreater(regular[0], 10, regular)
        self.assertTrue(all(2 <= n <= 8 for n in capped), capped)
        data = dict(pack=str(folder), enabled=True, width=920, height=540, live_cards=True)
        events = self.icon([dict(op='open')], 'textures', **data)
        a, b = self.session(events + [dict(op='wait_card_frame')] * 2, **data)[-2:]
        self.assertGreater(a['card_frame_revision'], 0)
        self.assertGreater(b['card_frame_revision'], a['card_frame_revision'])
        self.assertEqual(a['scene_revision'], b['scene_revision'])
        self.assertEqual(result['live_hashes'], 2)
        self.assertTrue(result['paused'])

    def test_catalog_filters_current_preview_and_right_click(self):
        data = dict(width=920,height=540,paint=True,enabled=True,source='equipped.zip',
                    settings=dict(favorites=['b.zip']), descriptor=dict(metadata=dict(name='Equipped')),
                    catalog=[dict(source='a.zip',name='Denied',selectable=False),dict(source='b.zip',name='Granted')])
        def press(x, y, button=1):
            return dict(op='mouse', x=x,y=y,button=button,value=1)
        frames = self.session([dict(op='open'),press(545,165),press(565,165),press(585,165),
                               press(466,215,2),dict(op='update',browsing=dict(source='b.zip',textures=['Target']))], **data)
        labels = lambda f: {item['text'] for item in f['text']}
        self.assertIn('Equipped', labels(frames[0]))
        preview = frames[0]['preview']
        self.assertEqual((preview['y'], preview['h']), (152.5 + 29, 171))
        name = next(p for p in frames[0]['text'] if p['text'] == 'Equipped' and p['x'] == 250)
        self.assertEqual(name['y'], 152.5 + 205)
        self.assertLess(preview['y'] + preview['h'], name['y'])
        self.assertNotIn('使用此模型', labels(frames[0]))
        reopened, = self.session([dict(op='open')], browse_loading='old-selection.zip', **data)
        self.assertIn('Equipped', labels(reopened))
        self.assertGreater(reopened['preview']['w'], 0)
        on_star = self.session([dict(op='open'),press(490,184,2)], **data)[-1]
        self.assertEqual((on_star['page'], on_star['clicked_model_source']), (2,'b.zip'))
        self.assertTrue(all('Denied' not in labels(f) and 'Granted' in labels(f) for f in frames[1:3]))
        self.assertIn('Denied', labels(frames[3]))
        self.assertEqual([(c['kind'], c['key']) for c in frames[4]['commands']], [('browse','b.zip')])
        self.assertEqual(frames[4]['page'], 2)
        self.assertIn('Target', labels(frames[5]))
        for frame in frames:
            gradient = [p for p in frame['paint'] if p['color'] & 0xffffff == 0x101010]
            self.assertEqual((gradient[0]['color'], gradient[-1]['color']), (0xc0101010, 0xd0101010))
            self.assertAlmostEqual(gradient[0]['w'],920)
            self.assertAlmostEqual(gradient[-1]['y'] + gradient[-1]['h'],540)

    def test_custom_link_requires_confirmation_and_escape_cancels(self):
        url = 'https://example.org/artist'
        data = dict(width=920,height=540,descriptor=dict(metadata=dict(link={'Artist website':url})))
        info = self.icon([dict(op='open')], 'info', **data)
        prompt = self.click(info, 'Artist website', **data)
        self.assertFalse(self.session(prompt, **data)[-1]['commands'])
        for cancel in [self.click(prompt, '取消', **data), prompt+[dict(op='key',key=27)]]:
            frame = self.session(cancel, **data)[-1]
            self.assertFalse(frame['commands'])
            self.assertIn('Artist website', {t['text'] for t in frame['text']})
        frame = self.session(self.click(prompt, '打开链接', **data), **data)[-1]
        self.assertEqual([(c['kind'],c['key']) for c in frame['commands']], [('link',url)])

    def test_sorted_animation_rows_with_author_description(self):
        data = dict(width=920,height=540,clips=['zeta','#ignored','alpha','——note'],
                    language={'gui.yes_steve_model.texture.button.alpha.desc':'Author note'})
        events = self.icon([dict(op='open')], 'textures', **data)
        frame = self.session(events+[dict(op='mouse', x=300,y=186)], **data)[-1]
        labels = [p['text'] for p in frame['text']]
        self.assertLess(labels.index('alpha'), labels.index('zeta'))
        self.assertTrue({'#ignored','——note'}.isdisjoint(labels))
        overlay = [p['text'] for p in frame['text'] if p['text'] in ('Author note','alpha')]
        self.assertLess(overlay.index('Author note'), len(overlay) - 1)
        self.assertEqual(overlay[-1], 'alpha')

    def test_java_idle_tooltip_is_available_without_author_translation(self):
        data = dict(width=920,height=540,clips=['idle'],locale='en_us')
        events = self.icon([dict(op='open')], 'textures', **data)
        frame = self.session(events+[dict(op='mouse',x=300,y=186)], **data)[-1]
        self.assertTrue({'Idle','Played when the player does nothing','idle'} <= {p['text'] for p in frame['text']})

    def test_author_avatar_decode_and_fallback(self):
        with tempfile.TemporaryDirectory() as folder:
            path = pathlib.Path(folder) / 'authors.zip'
            authors = [dict(name='A', avatar='face.png', contact={'web':'https://example.org'}),
                       dict(name='B', avatar='broken.png'), dict(name='C', avatar='  ')]
            geometry = {'minecraft:geometry':[{'description':{'texture_width':2,'texture_height':2},
                                               'bones':[{'name':'root'}]}]}
            with zipfile.ZipFile(path,'w') as archive:
                archive.writestr('ysm.json', json.dumps(dict(spec=2, metadata=dict(authors=authors),
                    files=dict(player=dict(model=dict(main='geo.json', arm='geo.json'), texture=['face.png'])))))
                archive.writestr('geo.json',json.dumps(geometry))
                archive.writestr('face.png',library_tests.png())
                archive.writestr('broken.png',b'bad png')
                archive.writestr('textures/gui/background.png', library_tests.png())
                archive.writestr('gui/foreground.png', library_tests.png())
            report = json.loads(subprocess.check_output([str(EXE), str(path)], encoding='utf-8'))
            self.assertEqual(sum('author avatar:' in w for w in report['warnings']), 1)
            frame, = json.loads(subprocess.check_output(
                [str(EXE), '--preview-mesh', str(path), json.dumps({'times': [0]})], encoding='utf-8'))
            self.assertTrue(frame['background'] and frame['foreground'])
            data = dict(pack=str(path), enabled=True, width=920, height=540, paint=True)
            home, = self.session([dict(op='open')], **data)
            self.assertEqual(home['preview_clip'], 'idle')
            self.assertNotIn('preview_foreground', home)
            self.assertFalse(any(p.get('image','').endswith('background.png') for p in home['paint']))
            info = self.icon([dict(op='open')], 'info', **data)
            frame = self.session(info + [dict(op='mouse',x=305,y=201)], **data)[-1]
            images = [p.get('image','') for p in frame['paint'] if p['w']==64 and p['h']==64]
            self.assertEqual([pathlib.PurePosixPath(name).name for name in images],
                             ['face.png','default_avatar.png','default_avatar.png'])
            self.assertIn('web: https://example.org', {t['text'] for t in frame['text']})

    def test_catalog_tooltip_stays_in_viewport_and_invalid_card_cannot_select(self):
        data = dict(width=420,height=250,paint=True,settings={'ui_scale':150},
                    catalog=[dict(source=f'{i}.zip',name=f'M{i}') for i in range(9)] +
                            [dict(source='z.zip',status='invalid',error='broken model ' * 30)])
        box = self.session([dict(op='open')], **data)[-1]
        target = next(t for t in box['text'] if t['text']=='!')
        x,y = target['x']+target['w']/2, target['y']+2
        frame = self.session([dict(op='open'),dict(op='mouse',x=x,y=y,button=1,value=1)], **data)[-1]
        self.assertEqual(frame['commands'],[])
        overlay = frame['paint'][frame['overlay_start']:]
        self.assertTrue(any('broken' in t['text'] for t in overlay))
        for item in overlay:
            self.assertGreaterEqual(min(item['x'],item['y']),0)
            self.assertLessEqual(item['x']+item['w'],data['width']+.1)
            self.assertLessEqual(item['y']+item['h'],data['height']+.1)

    def test_catalog_tooltip_localized_lines_and_shift_without_mouse_motion(self):
        row = dict(name='Fox', source='fox.zip', id='fox-id', version='1.2', tips='Fallback',
                   authors=[dict(name='Ada', role='Art'), dict(name='Bob', role='Rig')],
                   license=dict(type='CC0'), stats=dict(bones=2, cubes=3, faces=18), texture_count=4,
                   languages=dict(en_us={'metadata.name':'Fox model', 'metadata.tips':'First tip\nSecond tip',
                                         'metadata.authors.1.role':'Animation', 'metadata.authors.1.name':'Bo'}))
        events = [dict(op='open'), dict(op='mouse', x=410, y=200), dict(op='key', key=16),
                  dict(op='key', key=16, down=False)]
        _, before, during, after = self.session(events, catalog=[row], width=920, height=540, paint=True, locale='en_us')

        def lines(frame):
            return [(p['text'], p['color']) for p in frame['paint'][frame['overlay_start']:] if p['text']]
        normal = lines(before)
        self.assertEqual(normal, lines(after))
        for text, color in [('Fox model', 0xffffaa00), ('First tip', 0xffaaaaaa), ('Second tip', 0xffaaaaaa),
                            ('Art: Ada丨Animation: Bo', 0xff555555), ('CC0', 0xff555555),
                            ('Main model: 2 bones, 3 cubes, 18 faces', 0xffaaaaaa), ('Textures: 4', 0xffaaaaaa)]:
            self.assertIn((text, color), normal)
        for value in ('fox.zip', 'fox-id', '1.2'):
            self.assertNotIn((value, 0xff555555), normal)
            self.assertIn((value, 0xff555555), lines(during))

    def test_error_tooltip_wraps_words_and_shift_adds_root_cause(self):
        error = 'Cannot open model in archive\nMissing animation file inside the selected directory'
        data = dict(catalog=[dict(source='bad.zip', status='invalid', error=error)], locale='en_us',
                    paint=True, width=920, height=540)
        frames = self.session([dict(op='open'), dict(op='mouse', x=412, y=204), dict(op='key', key=16)], **data)
        normal, detailed = [f['paint'][f['overlay_start']:] for f in frames[-2:]]
        self.assertFalse(any('Missing' in p['text'] for p in normal))
        detail = [p for p in detailed if p['color'] == 0xff555555 and p['text']]
        self.assertIn('Missing', ' '.join(p['text'] for p in detail))
        self.assertFalse(any(p['text'].startswith('rchive') for p in detail))
        box = next(p for p in detailed if p['color'] == 0xf0100010)
        self.assertGreater(box['y'] + box['h'] - max(p['y'] + p['h'] for p in detail), 4)

    def test_denied_card_veil_is_above_its_portrait(self):
        from unittest.mock import patch
        import os
        builder = library_tests.ModelLibraryTests()
        builder.setUp()
        self.addCleanup(builder.doCleanups)
        builder.source('card.zip')
        with patch.dict(os.environ, YSM_CARDART_OFFLINE_ROOT=str(builder.models)):
            frame, = self.session([dict(op='open')], paint=True,
                                  catalog=[dict(source='card.zip', selectable=False)])
        images = [item['image'] for item in frame['paint'] if 'image' in item]
        self.assertLess(images.index('card.zip'), images.index('card_disabled'))

    def test_loading_overlay_six_positions_disable_and_completion(self):
        progress = dict(phase='downloading', completed=25, total=100)
        for position in range(6):
            settings = dict(hud_loading_state_position=position)
            events = [dict(op='update', loading_progress=progress, settings=settings), dict(op='open'),
                      dict(op='update', loading_progress=dict(phase='verifying'), settings=settings),
                      dict(op='update', loading_progress=progress, settings={**settings,'disable_loading_state_screen':True}),
                      dict(op='close'), dict(op='update', loading_progress=None, settings=settings)]
            frames = self.session(events, width=400, height=260, paint=True)
            x = (10,125,240)[position % 3]
            y = 10 if position < 3 else 175 if position == 4 else 230
            for frame in frames[:2]:
                bars = [(p['x'],p['y'],p['w'],p['h']) for p in frame['paint'] if p['color'] == 0xff00ff00]
                self.assertEqual(bars, [(x,y+12,37,10)])
                self.assertIn('正在下载模型 25%', {p['text'] for p in frame['text']})
            self.assertIn('正在校验模型', {p['text'] for p in frames[2]['text']})
            for frame in frames[3:]:
                self.assertFalse(any(p['color'] == 0xff00ff00 or '正在下载' in p['text'] for p in frame['paint']))
        for phase, label in [('loading','正在加载模型'),('preparing','正在准备模型')]:
            frame, = self.session([dict(op='update', loading_progress=dict(phase=phase))])
            self.assertIn(label, {t['text'] for t in frame['text']})

    def test_loading_overlay_fits_the_windows_font_atlas(self):
        for locale in ('zh_cn', 'en_us'):
            events = [dict(op='update', browse_loading='sample.zip'),
                      dict(op='update', browse_loading='', loading_progress=dict(phase='downloading', completed=75, total=100))]
            frames = self.session(events, width=512, height=277, locale=locale, paint=True)
            labels = []
            for frame in frames:
                caption = next(p for p in frame['paint'] if p['text'])
                labels.extend((caption, {**caption, 'w': 500}))
            with tempfile.TemporaryDirectory() as folder:
                source = pathlib.Path(folder) / 'labels.json'
                output = pathlib.Path(folder) / 'atlas.rgba'
                source.write_text(json.dumps(dict(density=5, labels=labels)), encoding='utf-8')
                atlas = subprocess.run([str(EXE), '--ui-text-atlas', str(source), str(output)],
                                       check=True, capture_output=True, encoding='utf-8', timeout=15)
            quads = json.loads(atlas.stdout)['quads']
            self.assertEqual(len(quads), 4)
            for measured, unrestricted in zip(quads[::2], quads[1::2]):
                self.assertEqual(measured['w'], unrestricted['w'], locale)

    def test_download_icon_paging_status_and_guest_commands(self):
        data = dict(width=920,height=540,paint=True,room=dict(active=True,rate_limit=1048576,
                    offers=[dict(key='peer|asset',title='Guest share')],assets=[dict(key='asset',title='Server asset',state='Timeout',retry=True)]),
                    players=[dict(id=str(i),name='Player '+str(i),state='Preparing') for i in range(3)])
        opened = [dict(op='open')]
        page = self.icon(opened,'download',**data)
        self.assertEqual(self.session(page,**data)[-1]['commands'], [])
        refreshed = self.session(self.click(page,'全部刷新',**data),**data)[-1]
        self.assertEqual([(c['kind'],c['key']) for c in refreshed['commands']], [('room','reload')])
        second = self.click(page,'>',**data)
        labels = {p['text'] for p in self.session(second,**data)[-1]['text']}
        self.assertTrue({'2/2','Guest share','Server asset','Timeout'}.issubset(labels))
        retry = self.session(self.click(second,'重试下载',**data),**data)[-1]['commands']
        self.assertEqual([(c['kind'],c['key']) for c in retry], [('room','select:asset')])
        self.assertNotIn('本场拒绝',labels)
        accepted = self.session(self.click(second,'接收分享',**data),**data)[-1]['commands']
        self.assertEqual([(c['kind'],c['key']) for c in accepted], [('room','offer:peer|asset')])
        self.assertEqual(self.session(self.click(second,'返回',**data),**data)[-1]['page'],1)
        reloaded = self.session(opened+[dict(op='key',key=116)],**data)[-1]
        self.assertEqual([c['kind'] for c in reloaded['commands']], ['reload'])

    def test_avatar_page_sliders_and_screen_drag(self):
        data = dict(width=920,height=540,paint=True,enabled=True)
        config = self.icon([dict(op='open')],'settings',**data)
        page = self.click(config,'纸娃娃设置',**data)
        frame = self.session(page,**data)[-1]
        for prefix, key in [('水平位置','hud_x'),('垂直位置','hud_y'),('尺寸','hud_size'),('角度','hud_yaw')]:
            label = next(t for t in frame['text'] if t['text'].startswith(prefix))
            event = dict(op='mouse',button=1,value=1,x=label['x']+label['w']*.75,y=label['y']+2)
            adjusted = self.session(page+[event],**data)[-1]
            self.assertEqual([c['key'] for c in adjusted['commands']], [key])
            self.assertTrue(adjusted['live_player_preview'])
        self.assertEqual(self.session(self.click(page,'返回',**data),**data)[-1]['page'],4)
        enabled = self.click(page,'显示 HUD 纸娃娃',**data)
        editing = self.click(enabled,'屏幕上直接调整',**data)
        hud = self.session(editing,**data)[-1]['hud']
        self.assertTrue(hud['editing'])
        x,y,w,h = hud['rect']
        x,y = x+w/2,y+h/2
        press = dict(op='mouse',button=1,value=1,x=x,y=y)
        move = dict(op='mouse',x=x+67,y=y-44)
        release = dict(op='mouse',button=1,value=0,x=move['x'],y=move['y'])
        resized = dict(op='mouse',button=4,value=120,x=move['x'],y=move['y'])
        result = self.session(editing+[press,move,release,resized],**data)
        self.assertEqual({c['key'] for c in result[-3]['commands']},{'hud_x','hud_y'})
        self.assertGreater(result[-1]['hud']['size'],hud['size'])
        controls = self.session(editing, **data)[-1]['paint']
        for color, count in [(0x9fffffff, 6), (0xffff0000, 4), (0xff00ff9f, 1), (0xff00009f, 1)]:
            self.assertGreaterEqual(sum(p['color'] == color for p in controls), count)
        rotation = [dict(op='mouse',button=2,value=1,x=x,y=y), dict(op='mouse',x=x+36,y=y)]
        rotated = self.session(editing+rotation, **data)[-1]
        self.assertEqual([(c['key'], c['value']) for c in rotated['commands']], [('hud_yaw',70)])
        reset = self.session(editing+rotation+[dict(op='key',key=82,alt=True)], **data)[-1]
        self.assertEqual({c['key'] for c in reset['commands']}, {'hud_size','hud_x','hud_y','hud_yaw'})
        toggle = dict(op='mouse',button=1,value=1,x=460,y=525)
        hidden, shown = self.session(editing+[toggle,toggle], **data)[-2:]
        self.assertTrue(hidden['hud']['editing'])
        self.assertEqual([f['commands'][0]['value'] for f in (hidden, shown)], [0,1])
        port = self.session(self.other_settings([dict(op='open')],**data),**data)[-1]
        self.assertFalse(any('纸娃娃' in t['text'] for t in port['text']))
        self.assertTrue(any('TaCZ' in t['text'] for t in port['text']))

    def test_model_folder_guide_uses_runtime_path_and_returns_to_library(self):
        data = dict(width=920,height=540,models_folder='D:/YSM Test/models')
        page = self.icon([dict(op='open')],'folder',**data)
        frame = self.session(page,**data)[-1]
        self.assertIn(data['models_folder'], {t['text'] for t in frame['text']})
        self.assertEqual(frame['commands'],[])
        self.assertEqual(self.session(self.click(page,'返回',**data),**data)[-1]['page'],1)

    def test_configuration_survives_restart_and_reads_legacy_aliases(self):
        with tempfile.TemporaryDirectory() as folder:
            args = dict(directory=folder)
            defaults = run('--ui-settings',args)
            saved = {key:not value for key,value in defaults.items() if isinstance(value,bool)}
            saved.update(sound_volume=13, ui_scale=125, hud_fps=25, hidden_players=['uuid:abc','123'],
                         hud_loading_state_position=5, loading_state_position=5, catalog_sort=2, hud_catalog_sort=2)
            run('--ui-settings',dict(args,values=saved))
            restored = run('--ui-settings',args)
            self.assertEqual({key:restored[key] for key in saved},saved)
            config = pathlib.Path(folder) / 'config' / 'ui-settings.json'
            config.write_text(json.dumps(dict(disable_other_model=True,loading_state_position=4)),encoding='utf8')
            migrated = run('--ui-settings',args)
            self.assertTrue(migrated['disable_other_models'])
            self.assertEqual(migrated['hud_loading_state_position'],4)

    def test_menu_fps_migrates_only_unmarked_legacy_default(self):
        with tempfile.TemporaryDirectory() as folder:
            args = dict(directory=folder)
            config = pathlib.Path(folder) / 'config' / 'ui-settings.json'
            config.parent.mkdir()
            for saved, expected in [({}, 0), ({'preview_fps': 60}, 0), ({'preview_fps': 30}, 30),
                                    ({'preview_fps': 60, 'preview_fps_v2': True}, 60),
                                    ({'preview_fps': 165}, 165), ({'preview_fps': 999}, 240),
                                    ({'preview_fps': 1}, 15)]:
                config.write_text(json.dumps(saved), encoding='utf8')
                migrated = run('--ui-settings', args)
                self.assertEqual(migrated['preview_fps'], expected, saved)
                self.assertTrue(migrated['preview_fps_v2'])
                run('--ui-settings', dict(args, values={}))
                self.assertEqual(json.loads(config.read_text())['preview_fps'], expected)
                self.assertEqual(run('--ui-settings', args)['preview_fps'], expected)

    def test_theme_setting_and_cursor_only_motion(self):
        data=dict(locale='en_us',width=960,height=540)
        frames=self.session([dict(op='open'),dict(op='mouse',x=2,y=2),dict(op='mouse',x=3,y=3)],**data)
        self.assertEqual(frames[-1]['scene_revision'],frames[-2]['scene_revision'])

    def test_typography_stays_inside_each_page_at_small_gui_sizes(self):
        for width,height in [(320,180),(640,360),(960,540),(480,640)]:
            events=[dict(op='open')]
            frames=self.session(events,width=width,height=height)
            for text in frames[-1]['text']:
                self.assertGreaterEqual(text['x'],0)
                self.assertGreaterEqual(text['y'],0)
                self.assertLessEqual(text['x']+text['w'],width+.1)
                self.assertLessEqual(text['y']+text['h'],height+.1)

    def test_shapes_are_submitted_as_bounded_meshes_not_thousands_of_draws(self):
        data=dict(catalog=[dict(source='a.zip'),dict(source='b.zip')])
        for width,height in [(512,288),(1480,880),(2560,1440)]:
            for page in ['models','textures','settings']:
                events=[dict(op='open')]
                if page!='models':events=self.icon(events,page,width=width,height=height,**data)
                frame=self.session(events,width=width,height=height,**data)[-1]
                self.assertGreater(frame['mesh_vertices'],100)
                self.assertLessEqual(frame['mesh_batches'],4)
                self.assertEqual(frame['mesh_vertices']%3,0)
            wheel=self.session([dict(op='open',wheel=True)],width=width,height=height)[-1]
            self.assertLessEqual(wheel['mesh_batches'],4)

    def test_multiple_native_screen_views_only_submit_ui_once_per_frame(self):
        self.assertEqual(run('--ui-frame-gate',['begin','render','render','render',
                         'begin','render','render','begin','render']),[True,False,False,True,False,True])

    def test_game_cannot_regrab_the_cursor_while_menu_remains_open(self):
        frames=run('--ui-mouse-capture',[dict(op='grab'),dict(op='open')]+
                   [dict(op='grab') for _ in range(120)]+[dict(op='close'),dict(op='grab')])
        self.assertFalse(frames[0]['blocked'])
        self.assertTrue(all(f['blocked'] for f in frames[1:-1]))
        self.assertFalse(frames[-1]['blocked'])

    def test_mouse_capture_ownership_does_not_affect_another_client(self):
        frames=run('--ui-mouse-capture',[dict(op='open',client=0),dict(op='grab',client=1),
                   dict(op='grab',client=0),dict(op='close'),dict(op='grab',client=0),dict(op='grab',client=1)])
        self.assertEqual([f['blocked'] for f in frames],[False,True,False,False])


class ExactSelectionTests(unittest.TestCase):
    setUp = library_tests.ModelLibraryTests.setUp
    source = library_tests.ModelLibraryTests.source
    preferences = library_tests.ModelLibraryTests.preferences
    run_library = library_tests.ModelLibraryTests.run_library

    def test_explicit_selection_never_falls_back_to_an_unrequested_model(self):
        self.source('a.zip'); self.source('b.zip')
        frames = self.run_library(['initial', dict(action='select', source='b.zip'),
                                  dict(action='select', source='../outside.zip')])
        self.assertEqual([f['library']['selected_source'] for f in frames], ['a.zip', 'b.zip', 'b.zip'])
        self.assertFalse(frames[-1]['attempt']['prepared'])

    def test_reload_selected_source_does_not_cycle_to_another_model(self):
        self.source('a.zip'); self.source('b.zip')
        frames = self.run_library(['initial', dict(action='select', source='a.zip')])
        self.assertEqual(frames[-1]['library']['selected_source'], 'a.zip')


class ModelPreviewTests(unittest.TestCase):
    def test_single_colored_face_matches_java_for_zero_one_two_and_three_negative_axes(self):
        fixtures = pathlib.Path(__file__).with_name('fixtures')
        with tempfile.TemporaryDirectory() as directory:
            output = pathlib.Path(directory) / 'faces.rgba'
            for source, south in (('SignedFaceLab.zip', [True, True, False, False]),
                                  ('SignedFaceLabAllCutout.zip', [False, True, False, False])):
                self.preview(fixtures / source, output, {'yaw': 0, 'pitch': 0})
                pixels = output.read_bytes()
                for y, expected in [(74, [True, False, True, True]), (149, south)]:
                    self.assertEqual([pixels[(y * 224 + x) * 4 + 3] != 0 for x in (27, 85, 140, 196)],
                                     expected, (source, y))

    def test_zero_or_omitted_texture_dimensions_match_native_64_pixel_preview(self):
        fixture = pathlib.Path(__file__).with_name('fixtures') / 'UvLabPlain.zip'
        with tempfile.TemporaryDirectory() as directory, zipfile.ZipFile(fixture) as source:
            root = pathlib.Path(directory)
            output = root / 'view.rgba'
            self.preview(fixture, output, {'yaw': 25, 'pitch': 18})
            reference = output.read_bytes()
            colors = {reference[i:i + 4] for i in range(0, len(reference), 4)}
            self.assertGreater(len(colors), 5)
            for width, height in ((0, 64), (64, 0), (0, 0), (None, None)):
                with self.subTest(width=width, height=height):
                    geometry = json.loads(source.read('geometry.json'))
                    description = geometry['minecraft:geometry'][0]['description']
                    for key, value in (('texture_width', width), ('texture_height', height)):
                        if value is None:
                            del description[key]
                        else:
                            description[key] = value
                    model = root / 'dimensions.zip'
                    with zipfile.ZipFile(model, 'w') as target:
                        for name in source.namelist():
                            target.writestr(name, json.dumps(geometry) if name == 'geometry.json' else source.read(name))
                    self.preview(model, output, {'yaw': 25, 'pitch': 18})
                    self.assertEqual(output.read_bytes(), reference)

    def test_portrait_resources_enforce_file_and_decoded_limits_and_discard_encoded_skin(self):
        budget = 32 * 1024 * 1024
        def inspect(path):
            return subprocess.run([str(EXE), '--portrait-resource', str(path)], capture_output=True, text=True, timeout=20)
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            model = root / 'parrot.geo.json'
            model.write_bytes(b'{}' + b' ' * (budget - 2))
            self.assertTrue(json.loads(inspect(model).stdout)['loaded'])
            with model.open('ab') as out:
                out.write(b' ')
            self.assertFalse(json.loads(inspect(model).stdout)['loaded'])
            skin = root / 'parrot.png'
            skin.write_bytes(png(2, 2, (0, 255, 0, 255)))
            with skin.open('r+b') as out:
                out.truncate(budget)
            normal = inspect(skin)
            self.assertEqual(normal.returncode, 0, normal.stderr)
            self.assertEqual(json.loads(normal.stdout), {'rgba_bytes': 16, 'encoded_capacity': 0})
            with skin.open('ab') as out:
                out.write(b'x')
            large_file = inspect(skin)
            self.assertNotEqual(large_file.returncode, 0)
            self.assertIn('resource limit', large_file.stderr)
            skin.write_bytes(png(2049, 2048, (0, 255, 0, 255)))
            large_image = inspect(skin)
            self.assertNotEqual(large_image.returncode, 0)
            self.assertIn('texture', large_image.stderr.lower())

    def test_hud_perched_model_requires_occupied_exact_side_and_uses_its_own_skin(self):
        def fixture(path, bones, color):
            source = pathlib.Path(__file__).with_name('fixtures') / 'UvLabPlain.zip'
            skin = png(16, 16, color)
            with zipfile.ZipFile(source) as template, zipfile.ZipFile(path, 'w') as out:
                geometry = json.loads(template.read('geometry.json'))
                geometry['minecraft:geometry'][0]['bones'] = bones
                for name in template.namelist():
                    data = template.read(name)
                    if name == 'geometry.json':
                        data = json.dumps(geometry)
                    elif name == 'texture.png':
                        data = skin
                    out.writestr(name, data)

        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            hero, bird, frame = root / 'hero.zip', root / 'bird.zip', root / 'view.rgba'
            def cube(name, extent):
                return {'name': name, 'pivot': [0, 0, 0], 'cubes': [{'origin': [0, 0, 0], 'size': extent, 'uv': [0, 0]}]}
            fixture(hero, [cube('body', [4, 8, 3]),
                           {'name': 'RightShoulderLocator', 'parent': 'body', 'pivot': [6, 6, 0]},
                           {'name': 'LeftShoulderLocator2', 'parent': 'body', 'pivot': [-6, 6, 0]}], (255, 0, 0, 255))
            fixture(bird, [cube('bird', [2, 3, 2])], (0, 255, 0, 255))
            def pixels(**sides):
                report = self.preview(hero, frame, {'yaw': 0, 'pitch': 10, 'shoulder_pack': str(bird), **sides})
                width = report['width']
                padding = (width - 224) // 2
                red, green_count = set(), 0
                for i, (r, g, b, a) in enumerate(struct.iter_unpack('BBBB', frame.read_bytes())):
                    if r > 100 and g < 20:
                        red.add((i % width - padding, i // width - padding))
                    if g > 100 and r < 20:
                        green_count += 1
                return red, green_count
            body, _ = pixels()
            self.assertTrue(body)
            def green(**sides):
                red, green_count = pixels(**sides)
                self.assertEqual(red, body)
                return green_count
            self.assertEqual(green(), 0)
            self.assertEqual(green(left=True), 0)
            self.assertGreater(green(right=True), 150)
            self.assertEqual(green(), 0)

    def test_java_signed_shell_shows_black_core_with_default_and_cutout_material(self):
        fixtures = pathlib.Path(__file__).with_name('fixtures')
        with tempfile.TemporaryDirectory() as directory:
            output = pathlib.Path(directory) / 'shells.rgba'
            for source in ('SignedCubeLab.zip', 'SignedCubeLabAllCutout.zip'):
                self.preview(fixtures / source, output, {'yaw': 0, 'pitch': 0})
                frame = output.read_bytes()
                for y in (74, 149):
                    samples = [frame[(y * 224 + x) * 4:(y * 224 + x) * 4 + 4]
                               for x in (27, 85, 140, 196)]
                    self.assertEqual(samples[0], bytes((0, 0, 0, 255)))
                    self.assertTrue(all(r < g < b and a == 255 for r, g, b, a in samples[1:]))

    def test_native_preview_crossing_faces_resolve_per_pixel_and_transparent_holes_show_through(self):
        fixture = pathlib.Path(__file__).with_name('fixtures') / 'MeshCoordinateLab.zip'
        def quad(name, left, right, u):
            mesh = dict(normalized_uvs=True, positions=[[-4,-4,left],[4,-4,right],[4,4,right],[-4,4,left]],
                        normals=[[0,0,1]], uvs=[[u,.5]], polys=[[[i,0,0] for i in range(4)]])
            return dict(name=name, poly_mesh=mesh)
        bones = [quad('red',-2,2,.125), quad('blue',2,-2,.375), quad('hole',-3,-3,.625)]
        colors = bytes([255,0,0,255, 0,0,255,255, 0,255,0,0, 0,255,0,128])
        def chunk(name, body):
            return struct.pack('>I',len(body))+name+body+struct.pack('>I',zlib.crc32(name+body))
        skin = (b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>2I5B',4,1,8,6,0,0,0))
                +chunk(b'IDAT',zlib.compress(b'\0'+colors))+chunk(b'IEND',b''))
        with tempfile.TemporaryDirectory() as folder, zipfile.ZipFile(fixture) as src:
            root = pathlib.Path(folder)
            output = root/'test.rgba'
            def draw(surfaces, flat=False):
                model = root/'cross.zip'
                doc = json.loads(src.read('body.json'))
                doc['minecraft:geometry'][0]['bones'] = surfaces
                with zipfile.ZipFile(model,'w') as dest:
                    for name in src.namelist():
                        dest.writestr(name, json.dumps(doc) if name=='body.json' else skin if name=='atlas.png' else src.read(name))
                self.preview(model,output,dict(gpu=True,flatten_depth=flat,yaw=0,pitch=10))
                frame=output.read_bytes()
                return [tuple(frame[(112*224+x)*4:(112*224+x)*4+4]) for x in (58,166)]
            expected = [(255,0,0,255),(0,0,255,255)]
            self.assertEqual(draw(bones),expected)
            self.assertEqual(draw(list(reversed(bones))),expected)
            wrong = draw(bones,flat=True)
            self.assertEqual(wrong[0],wrong[1])
            self.assertEqual(draw(bones+[quad('glass',-4,-4,.875)]),[(127,128,0,255),(0,128,127,255)])
            self.assertEqual(draw(bones+[quad('glass',4,4,.875)]),expected)

    def test_polygon_uv_rows_match_bedrock_world_calibration(self):
        source = pathlib.Path(__file__).with_name('fixtures') / 'MeshCoordinateLab.zip'
        with tempfile.TemporaryDirectory() as directory:
            output = pathlib.Path(directory) / 'mesh.rgba'
            self.preview(source, output, dict(yaw=0, pitch=10))
            image = output.read_bytes()
            colors = [image[(112*224+x)*4:(112*224+x)*4+4] for x in (34, 112, 190)]
            red, blue = bytes((250, 20, 15, 255)), bytes((18, 25, 248, 255))
            self.assertEqual(colors, [red, blue, red])

    def test_candidate_clip_loops_in_gui_even_with_an_authored_main_controller(self):
        with tempfile.TemporaryDirectory() as temp:
            root = pathlib.Path(temp)
            pack = root / '角色.zip'
            geometry = {'minecraft:geometry': [{'description': {'texture_width': 2, 'texture_height': 2},
                         'bones': [{'name': 'arm', 'pivot': [0, 0, 0]}]}]}
            descriptor = {'spec': 2, 'metadata': {'name': '预览测试'}, 'files': {'player': {
                'model': {'main': 'main.json', 'arm': 'main.json'}, 'texture': ['skin.png'],
                'animation': {'main': 'anim.json'}, 'animation_controllers': ['ctrl.json']}}}
            clips = {'dance': {'animation_length': 1, 'bones': {'arm': {'position': {
                        '0.0': [0, 0, 0], '1.0': [0, 8, 0]}}}},
                     'other': {'loop': True, 'bones': {'arm': {'position': [0, 0, 0]}}}}
            controllers = {'player.main': {'initial_state': 'default', 'states': {'default': {'animations': ['other']}}}}
            with zipfile.ZipFile(pack, 'w') as archive:
                for key, value in {'ysm.json': descriptor, 'main.json': geometry,
                                   'anim.json': {'animations': clips},
                                   'ctrl.json': {'animation_controllers': controllers}}.items():
                    archive.writestr(key, json.dumps(value))
                archive.writestr('skin.png', library_tests.png())
            def offset(time):
                report = self.preview(pack, root / 'frame.rgba', dict(clip='dance', time=time, inspect=True))
                return report['evaluation']['pose']['arm']['position'][1]
            self.assertAlmostEqual(offset(.5), 4, places=4)
            self.assertAlmostEqual(offset(1.5), 4, places=4)

    def preview(self, source, output, options):
        result=subprocess.run([str(EXE),'--model-preview',str(source),str(output),json.dumps(options)],
                              capture_output=True,encoding='utf-8',timeout=20)
        self.assertEqual(result.returncode,0,result.stderr)
        return json.loads(result.stdout)

    def test_cube_uv_layout_matches_six_colored_java_menu_views(self):
        fixtures = pathlib.Path(__file__).with_name('fixtures')
        palette = {'north': (255, 10, 10), 'south': (20, 20, 255), 'east': (10, 255, 30),
                   'west': (200, 0, 200), 'up': (255, 255, 10), 'down': (5, 255, 255)}
        shades = (0.55, 0.73, 0.87, 1.0)
        views = {'north': (0, 0), 'south': (180, 0), 'west': (90, 0), 'east': (-90, 0),
                 'down': (0, 90), 'up': (0, -90)}
        swapped = {'east': 'west', 'west': 'east', 'up': 'down', 'down': 'up'}

        with tempfile.TemporaryDirectory() as directory:
            output = pathlib.Path(directory) / 'view.rgba'
            def draw(mode, yaw, pitch):
                self.preview(fixtures / f'UvLab{mode}.zip', output, {'yaw': yaw, 'pitch': pitch})
                return output.read_bytes()

            for mode in ('Plain', 'BoneMirror', 'CubeMirror', 'MissingSize'):
                for face, (yaw, pitch) in views.items():
                    with self.subTest(mode=mode, face=face):
                        data = draw(mode, yaw, pitch)
                        color = swapped.get(face, face) if mode.endswith('Mirror') else face
                        order = (2, 3, 0, 1) if color == 'down' else (0, 1, 2, 3)
                        if mode == 'CubeMirror':
                            order = (order[1], order[0], order[3], order[2])
                        if mode == 'MissingSize' and face == 'north':
                            order = (0, 0, 0, 0)
                        for (x, y), shade in zip(((86, 86), (138, 86), (86, 138), (138, 138)), order):
                            offset = (y * 224 + x) * 4
                            expected = bytes([*(round(c * shades[shade]) for c in palette[color]), 255])
                            self.assertEqual(data[offset:offset+4], expected)

            for face, (yaw, pitch) in views.items():
                expected_side = swapped[face] if face in ('west', 'east') else face
                with self.subTest(mode='BoxMirror', face=face):
                    side_yaw, side_pitch = views[expected_side]
                    correction = 10 if face in ('east', 'west') else 0
                    self.assertEqual(draw('BoxMirror', yaw, pitch + correction),
                                     draw('Box', side_yaw, side_pitch + correction))

            top = {tuple(round(channel * shade) for channel in palette['up']) for shade in shades}
            for yaw in (0, 90, 180, -90):
                data = draw('Plain', yaw, 0)
                count = sum(tuple(data[i:i+3]) in top for i in range(0, len(data), 4))
                self.assertGreater(count, 1000, yaw)

    def test_cube_inherits_only_its_own_bones_inflate_and_explicit_zero_wins(self):
        with tempfile.TemporaryDirectory() as directory:
            root = pathlib.Path(directory)
            source = root / 'model'
            source.mkdir()
            with zipfile.ZipFile(pathlib.Path(__file__).with_name('fixtures') / 'WorldInputs.zip') as z:
                z.extractall(source)
            anchor = {'name': 'anchor', 'cubes': [{'origin': [12, 0, 1], 'size': [2, 3, 2], 'uv': [0, 0]}]}
            cube = {'origin': [0, 0, 0], 'size': [3, 4, 3], 'uv': [0, 0]}

            def draw(bone_values=None, cube_values=None, parent_values=None):
                bone = dict(name='body', parent='parent', cubes=[dict(cube, **(cube_values or {}))], **(bone_values or {}))
                bones = [anchor, dict(name='parent', **(parent_values or {})), bone]
                model = {'description': {'texture_width': 4, 'texture_height': 4}, 'bones': bones}
                (source / 'geometry.json').write_text(json.dumps({'minecraft:geometry': [model]}), encoding='utf-8')
                output = root / 'image.rgba'
                self.preview(source, output, dict(yaw=17, pitch=8))
                return output.read_bytes()

            base = draw()
            self.assertGreater(sum(1 for alpha in base[3::4] if alpha), 0)
            for value in (1.5, -0.5):
                with self.subTest(value=value):
                    explicit = draw(cube_values={'inflate': value})
                    self.assertNotEqual(explicit, base)
                    self.assertEqual(draw({'inflate': value}), explicit)
                    self.assertEqual(draw({'inflate': value}, {'inflate': 0}), base)
                    self.assertEqual(draw(parent_values={'inflate': value}), base)

    def test_authored_hidden_props_remain_hidden_and_source_is_readonly(self):
        before=hashlib.sha256(SAMPLE.read_bytes()).hexdigest()
        with tempfile.TemporaryDirectory() as temp:
            report=self.preview(SAMPLE,pathlib.Path(temp)/'preview.rgba',dict(inspect=True))
        self.assertEqual(report['evaluation']['expression_failures'],0)
        self.assertEqual(report['evaluation']['pose']['MiaoJian']['scale'],[0,0,0])
        self.assertEqual(report['evaluation']['pose']['gui']['scale'],[0,0,0])
        self.assertEqual(hashlib.sha256(SAMPLE.read_bytes()).hexdigest(),before)

    def test_default_preview_faces_the_model_front_instead_of_its_back(self):
        def chunk(kind,data):
            return struct.pack('>I',len(data))+kind+data+struct.pack('>I',zlib.crc32(kind+data))
        image=(b'\x89PNG\r\n\x1a\n'+chunk(b'IHDR',struct.pack('>2I5B',2,1,8,6,0,0,0))
               +chunk(b'IDAT',zlib.compress(b'\0\xff\0\0\xff\0\0\xff\xff'))+chunk(b'IEND',b''))
        descriptor={'spec':2,'metadata':{'name':'Front/back test'},'files':{'player':{
            'model':{'main':'main.json','arm':'main.json'},'animation':{'main':'animation.json'},'texture':['texture.png']}}}
        geometry={'minecraft:geometry':[{'description':{'texture_width':2,'texture_height':1},'bones':[{
            'name':'root','pivot':[0,0,0],'cubes':[{'origin':[-4,0,-2],'size':[8,8,4],
            'uv':{'north':{'uv':[0,0],'uv_size':[1,1]},'south':{'uv':[1,0],'uv_size':[1,1]}}}]}]}]}
        with tempfile.TemporaryDirectory() as temp:
            temp=pathlib.Path(temp);source=temp/'model.zip'
            with zipfile.ZipFile(source,'w') as archive:
                archive.writestr('ysm.json',json.dumps(descriptor));archive.writestr('main.json',json.dumps(geometry))
                archive.writestr('animation.json','{"animations":{"idle":{"loop":true}}}');archive.writestr('texture.png',image)
            for yaw,channel in [(0,0),(180,2)]:
                output=temp/('view'+str(yaw)+'.rgba');self.preview(source,output,dict(yaw=yaw))
                pixels=output.read_bytes();offset=(112*224+112)*4
                self.assertGreater(pixels[offset+channel],150)
                self.assertEqual(pixels[offset+3],255)


class UiFontTests(unittest.TestCase):
    def test_font_is_rasterized_at_window_density_with_smooth_alpha_edges(self):
        with tempfile.TemporaryDirectory() as temp:
            temp=pathlib.Path(temp);source=temp/'text.json';output=temp/'font.rgba'
            data={'density':5,'labels':[dict(text='模型设置 Animation',x=5,y=8,w=130,h=14,scale=.537,color=0xff247968)]}
            source.write_text(json.dumps(data,ensure_ascii=False),encoding='utf-8')
            result=subprocess.run([str(EXE),'--ui-text-atlas',str(source),str(output)],capture_output=True,encoding='utf-8',timeout=15)
            self.assertEqual(result.returncode,0,result.stderr);report=json.loads(result.stdout);raw=output.read_bytes()
            self.assertEqual(report['density'],5)
            self.assertEqual(len(raw),report['width']*report['height']*4)
            self.assertEqual(len(report['quads']),1)
            self.assertGreater(len({a for a in raw[3::4] if 0<a<255}),8)
            visible=[tuple(raw[i:i+3]) for i in range(0,len(raw),4) if raw[i+3]>128]
            self.assertTrue(visible)
            self.assertTrue(all(rgb==(0x24,0x79,0x68) for rgb in visible))
