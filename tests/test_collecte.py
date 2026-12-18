import io
import json
import tempfile
import unittest
import zipfile
from pathlib import Path
from unittest.mock import patch
import sys
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from cain_collecte import Store, Reader, collect, normalize, MAX_TEXT


class FakeReader:
    def __init__(self):
        self.urls = []

    def read(self, url):
        self.urls.append(url)
        if 'erreur' in url:
            raise ValueError('Accès refusé')
        return {'url': url, 'texte': (url + ' texte documentaire. ') * 20,
                'format': 'text/html', 'liens': ['https://exemple.org/b', 'https://exemple.org/a']}


class CollectTests(unittest.TestCase):
    def test_editorial_content_excludes_page_boilerplate(self):
        from cain_collecte import Links
        parser = Links()
        parser.feed('<header>Menu</header><main><h1>Python</h1><p>Le contenu utile.</p></main><p>Publicité</p>')
        self.assertIn('Le contenu utile.', parser.text())
        self.assertNotIn('Menu', parser.text())
        self.assertNotIn('Publicité', parser.text())

    def test_duplicates_keep_provenance_without_duplicate_training(self):
        with tempfile.TemporaryDirectory() as tmp:
            s = Store(tmp)
            doc = {'url': 'https://exemple.org/a', 'texte': 'Un texte documentaire. ' * 20, 'format': 'text/html'}
            self.assertTrue(s.add(doc))
            self.assertFalse(s.add(doc))
            self.assertFalse(s.add({**doc, 'url': 'https://autre.example/b'}))
            self.assertEqual(len((Path(tmp) / 'index.txt').read_text().splitlines()), 1)
            self.assertEqual(len(Store(tmp).sources), 2)
            record = s.sources[doc['url']]
            self.assertIn('date', record)
            self.assertEqual(len(record['sha256']), 64)
            import hashlib
            self.assertEqual(hashlib.sha256((Path(tmp)/'documents'/record['fichier']).read_bytes()).hexdigest(), record['sha256'])

    def test_bounded_crawl_and_failure_do_not_train_any_model(self):
        with tempfile.TemporaryDirectory() as tmp, patch('sys.stdout', new=io.StringIO()), patch('sys.stderr', new=io.StringIO()):
            r = FakeReader()
            self.assertEqual(collect(['https://exemple.org/erreur', 'https://exemple.org/a'], Store(tmp), pages=2, depth=2, reader=r), 2)
            self.assertEqual(r.urls.count('https://exemple.org/a'), 1)
            self.assertFalse((Path(tmp) / 'cain-web.bin').exists())

    def test_utf8_is_bounded_in_bytes_not_characters(self):
        s = normalize('é🐈' * 100000)
        self.assertLessEqual(len(s.encode()), MAX_TEXT)
        self.assertNotIn('\ufffd', s)
        self.assertNotIn('\0', normalize('a\0b'))

    def test_bad_index_cannot_reference_arbitrary_file(self):
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / 'sources.json').write_text(json.dumps({'x': {'fichier': '../../secret'}}))
            with self.assertRaises(ValueError):
                Store(tmp)

    def test_pdf_uses_real_extractor(self):
        reader = Reader()
        class Result:
            returncode = 0
            stdout = b'PDF document content. ' * 30
        with patch('cain_collecte.public_url'), patch.object(reader, 'allowed', return_value=True), patch.object(reader, 'download', return_value=(b'%PDF-test', 'application/pdf', 'utf-8', 'https://exemple.org/a.pdf')), patch('cain_collecte.subprocess.run', return_value=Result()) as run:
            page = reader.read('https://exemple.org/a.pdf')
        self.assertIn('PDF document', page['texte'])
        self.assertEqual(run.call_args.args[0][0], 'pdftotext')

    def test_epub_is_parsed_without_extracting_archive(self):
        raw = io.BytesIO()
        with zipfile.ZipFile(raw, 'w') as z:
            z.writestr('chapter.xhtml', '<html><p>' + 'Un chapitre lisible. ' * 30 + '</p></html>')
        reader = Reader()
        with patch('cain_collecte.public_url'), patch.object(reader, 'allowed', return_value=True), patch.object(reader, 'download', return_value=(raw.getvalue(), 'application/epub+zip', 'utf-8', 'https://exemple.org/a.epub')):
            page = reader.read('https://exemple.org/a.epub')
        self.assertIn('Un chapitre lisible.', page['texte'])

    def test_disallowed_robot_never_downloads_document(self):
        reader = Reader()
        with patch('cain_collecte.public_url'), patch.object(reader, 'allowed', return_value=False), patch.object(reader, 'download') as download:
            with self.assertRaisesRegex(ValueError, 'robots'):
                reader.read('https://exemple.org/interdit')
        download.assert_not_called()


if __name__ == '__main__':
    unittest.main()
