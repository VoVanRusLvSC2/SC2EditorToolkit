import unittest
from app.sc2native.components import DiffText, compare_components


class DiffTest(unittest.TestCase):
    def test_timestamp(self):
        from unittest.mock import patch
        from app.sc2native.components import list_members
        with patch('app.sc2native.components.subprocess.run') as run:
            run.return_value.returncode=0
            run.return_value.stdout=b' 42 enUS 2026-01-02 03:04:05  My Map.xml'
            self.assertEqual(list_members('copy','tool')[0]['name'],'My Map.xml')

    def test_scope(self):
        cache=DiffText(4)
        def snapshot(sha, locale):
            row=dict(key=locale+':x.xml',locale=locale,name='X.xml',sha256=sha,bytes=2)
            cache.remember(row,sha)
            return dict(members={row['key']:row},count=1,complete=True)
        a,b=snapshot('aa','ruRU'),snapshot('bb','ruRU')
        self.assertIn('+bb',compare_components(a,b,include_diffs=True,diff_text=cache)['changes'][0]['textDiff'])
        c=snapshot('cc','enUS')
        self.assertEqual(compare_components(b,c)['removed'],1)
        self.assertEqual(len(cache.entries),2)
