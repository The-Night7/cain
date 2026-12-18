#!/usr/bin/env python3
"""Collecte documentaire pour le réseau C. Aucun appel de modèle de langage."""
from __future__ import annotations

import argparse
import hashlib
import io
import zipfile
import xml.etree.ElementTree as ET
import json
import os
import re
import subprocess
import sys
import tempfile
from collections import deque
from datetime import datetime, timezone
from pathlib import Path
from urllib.error import HTTPError
from urllib.parse import urldefrag, urljoin, urlparse
from urllib.request import Request, build_opener
from urllib.robotparser import RobotFileParser

from cain_web import USER_AGENT, PageText, PublicRedirects, public_url, search_web

ROOT = Path(__file__).resolve().parent
DEFAULT_STORE = ROOT / 'cerveau' / 'web'
MAX_BYTES = 8_000_000
MAX_TEXT = 180_000


class Links(PageText):
    def __init__(self):
        super().__init__()
        self.links = []

    def feed(self, data):
        # Priorité au corps éditorial ; les menus et bandeaux ne sont pas des connaissances.
        for tag in ('main', 'article'):
            match = re.search(r'<' + tag + r'\b[^>]*>([\s\S]*?)</' + tag + r'\s*>', data, re.IGNORECASE)
            if match:
                data = match.group(0)
                break
        super().feed(data)

    def handle_starttag(self, tag, attrs):
        super().handle_starttag(tag, attrs)
        if tag == 'a':
            value = dict(attrs).get('href', '')
            if value and len(self.links) < 500:
                self.links.append(value)


def atomic_text(path, text):
    path.parent.mkdir(parents=True, exist_ok=True)
    fd, tmp = tempfile.mkstemp(prefix='.collecte-', dir=path.parent)
    try:
        with os.fdopen(fd, 'w', encoding='utf-8') as f:
            f.write(text)
        os.replace(tmp, path)
    finally:
        if os.path.exists(tmp):
            os.unlink(tmp)


def normalize(text):
    text = ''.join(c for c in text if c in '\n\t' or ord(c) >= 32)
    text = '\n'.join(' '.join(s.split()) for s in text.splitlines() if s.strip())
    return text.encode('utf-8')[:MAX_TEXT].decode('utf-8', errors='ignore')


class Reader:
    def __init__(self):
        self.http = build_opener(PublicRedirects())
        self.robots = {}

    def download(self, url, limit=MAX_BYTES, opener=None):
        public_url(url)
        req = Request(url, headers={'User-Agent': USER_AGENT, 'Accept': 'text/html,text/plain,application/pdf,application/json,application/xml'})
        with (opener or self.http).open(req, timeout=20) as r:
            raw = r.read(limit + 1)
            if len(raw) > limit:
                raise ValueError(f'Document trop volumineux (maximum {limit} octets).')
            return raw, r.headers.get_content_type(), r.headers.get_content_charset() or 'utf-8', r.geturl()

    def allowed(self, url):
        p = urlparse(url)
        origin = f'{p.scheme}://{p.netloc}'
        if origin not in self.robots:
            robots = RobotFileParser(origin + '/robots.txt')
            try:
                raw, _, _, _ = self.download(origin + '/robots.txt', 500_000)
                robots.parse(raw.decode('utf-8', errors='replace').splitlines())
            except HTTPError as e:
                if e.code == 404:
                    robots.parse([])
                    robots.allow_all = True
                else:
                    raise ValueError(f'robots.txt indisponible (HTTP {e.code}), collecte arrêtée pour ce site.') from e
            self.robots[origin] = robots
        return self.robots[origin].can_fetch(USER_AGENT, url)

    def read(self, url):
        public_url(url)
        if not self.allowed(url):
            raise ValueError('Collecte interdite par robots.txt.')
        reader = self
        class DocumentRedirects(PublicRedirects):
            def redirect_request(self, req, fp, code, msg, headers, newurl):
                public_url(newurl)
                if not reader.allowed(newurl):
                    raise ValueError('Collecte interdite pour la destination de redirection.')
                return super().redirect_request(req, fp, code, msg, headers, newurl)
        raw, kind, charset, final_url = self.download(url, opener=build_opener(DocumentRedirects()))
        if final_url != url and not self.allowed(final_url):
            raise ValueError('Collecte interdite pour la destination de redirection.')
        links = []
        if kind == 'application/pdf' or raw.startswith(b'%PDF-'):
            try:
                p = subprocess.run(['pdftotext', '-f', '1', '-l', '100', '-', '-'], input=raw,
                                   capture_output=True, timeout=30)
            except FileNotFoundError as e:
                raise ValueError('Lecture PDF : installe poppler (pdftotext).') from e
            if p.returncode:
                raise ValueError('PDF illisible, chiffré ou nécessitant un OCR.')
            text = p.stdout.decode('utf-8', errors='replace')
        elif kind in ('application/epub+zip', 'application/vnd.openxmlformats-officedocument.wordprocessingml.document') or urlparse(final_url).path.lower().endswith(('.epub', '.docx')):
            with zipfile.ZipFile(io.BytesIO(raw)) as z:
                entries = [v for v in z.infolist() if v.filename.lower().endswith(('.html', '.htm', '.xhtml', '.txt')) or v.filename == 'word/document.xml']
                if len(entries) > 1000 or sum(v.file_size for v in entries) > 20_000_000 or any(v.file_size > 2_000_000 for v in entries):
                    raise ValueError('Archive documentaire trop volumineuse.')
                parts = []
                for entry in entries:
                    content = z.read(entry).decode('utf-8', errors='replace')
                    if entry.filename == 'word/document.xml':
                        parts.append(' '.join(ET.fromstring(content).itertext()))
                    elif entry.filename.endswith('.txt'):
                        parts.append(content)
                    else:
                        parser = PageText(); parser.feed(content); parts.append(parser.text())
                text = '\n\n'.join(parts)
        elif kind in ('text/html', 'application/xhtml+xml'):
            parser = Links()
            parser.feed(raw.decode(charset, errors='replace'))
            text = parser.text()
            for href in parser.links:
                target = urldefrag(urljoin(final_url, href))[0]
                if urlparse(target).scheme in ('http', 'https') and urlparse(target).hostname == urlparse(final_url).hostname:
                    links.append(target)
        elif kind.startswith('text/') or kind in ('application/json', 'application/xml', 'application/rss+xml', 'application/atom+xml'):
            text = raw.decode(charset, errors='replace')
            if kind == 'application/json':
                text = json.dumps(json.loads(text), ensure_ascii=False, indent=2)
            elif 'xml' in kind:
                parser = PageText(); parser.feed(text); text = parser.text()
        else:
            raise ValueError(f'Format non pris en charge : {kind}.')
        text = normalize(text)
        if len(text) < 200:
            raise ValueError('Texte trop court, page vide ou nécessitant JavaScript/OCR.')
        # Un CAPTCHA n'est pas un document à apprendre.
        prefix = text[:1200].lower()
        if any(s in prefix for s in ('verify you are human', 'checking your browser', 'enable javascript and cookies to continue')):
            raise ValueError('Page de blocage détectée ; contenu écarté.')
        return {'url': final_url, 'texte': text, 'format': kind, 'liens': links,
                'tronque': len(text.encode()) >= MAX_TEXT - 4, 'limite_pages_pdf': 100 if kind == 'application/pdf' else None}


class Store:
    def __init__(self, path):
        self.path = Path(path)
        metadata = self.path / 'sources.json'
        self.sources = json.loads(metadata.read_text()) if metadata.exists() else {}
        if not isinstance(self.sources, dict) or any(not isinstance(v, dict) or not re.fullmatch(r'[0-9a-f]{64}\.txt', str(v.get('fichier', ''))) for v in self.sources.values()):
            raise ValueError('Index de sources invalide.')

    def add(self, doc):
        text = doc['texte']
        digest = hashlib.sha256(text.encode()).hexdigest()
        filename = digest + '.txt'
        target = self.path / 'documents' / filename
        duplicate = target.exists()
        current = dict(self.sources)
        current[doc['url']] = {'url': doc['url'], 'fichier': filename, 'sha256': digest,
                               'date': datetime.now(timezone.utc).isoformat(), 'caracteres': len(text),
                               'format': doc['format'], 'tronque': doc.get('tronque', False), 'limite_pages_pdf': doc.get('limite_pages_pdf')}
        files = sorted({v['fichier'] for v in current.values()})
        if len(files) > 1000:
            raise ValueError('Corpus limité à 1000 documents. Utilise un autre dossier ou trie les sources.')
        total = sum((len(text.encode()) if f == filename else (self.path / 'documents' / f).stat().st_size) for f in files)
        if total > 20 * 1024 * 1024:
            raise ValueError('Corpus limité à 20 Mo de texte nettoyé.')
        if not duplicate or target.read_bytes() != text.encode():
            atomic_text(target, text)
        # Un seul fichier de texte peut être référencé par plusieurs URL sans doubler son poids.
        atomic_text(self.path / 'sources.json', json.dumps(current, ensure_ascii=False, indent=2))
        atomic_text(self.path / 'index.txt', ''.join(f + '\n' for f in files))
        self.sources = current
        return not duplicate


def collect(urls, store, pages=3, depth=0, reader=None):
    reader = reader or Reader()
    queue = deque((u, 0) for u in urls)
    seen = set()
    read = added = failures = 0
    # Limites explicites : pas d'exploration infinie ni d'apprentissage de l'Internet entier.
    while queue and read < pages and len(seen) < pages * 4:
        url, level = queue.popleft()
        url = urldefrag(url)[0]
        if url in seen:
            continue
        seen.add(url)
        try:
            doc = reader.read(url)
            added += store.add(doc)
            read += 1
            print(f'Lu : {doc["url"]} | {len(doc["texte"])} caractères', flush=True)
            print('Extrait du document : ' + doc['texte'][:260].replace('\n', ' '), flush=True)
            if level < depth:
                queue.extend((u, level + 1) for u in doc.get('liens', []))
        except (ValueError, OSError, subprocess.SubprocessError, zipfile.BadZipFile, ET.ParseError, RuntimeError) as e:
            failures += 1
            print(f'Écarté : {url} — {e}', file=sys.stderr, flush=True)
    print(f'{read} document(s) lu(s), {added} nouveau(x) texte(s), {failures} échec(s).', flush=True)
    print('Lecture et stockage terminés ; les poids ne changent que pendant entrainer-web.', flush=True)
    return read


def main(argv=None):
    p = argparse.ArgumentParser(description='Internet documentaire pour le réseau de Cain, sans autre IA.')
    p.add_argument('action', choices=['chercher', 'lire', 'explorer', 'apprendre', 'sources'])
    p.add_argument('cible', nargs='?', default='')
    p.add_argument('--pages', type=int, default=3)
    p.add_argument('--profondeur', type=int, default=0)
    p.add_argument('--etapes', type=int, default=20)
    p.add_argument('--dossier', type=Path, default=DEFAULT_STORE)
    args = p.parse_args(argv)
    if not 1 <= args.pages <= 20 or not 0 <= args.profondeur <= 2 or not 1 <= args.etapes <= 10000:
        p.error('Limites : 1–20 pages, profondeur 0–2, étapes 1–10000.')
    try:
        store = Store(args.dossier)
        if args.action == 'sources':
            for v in store.sources.values():
                print(f'{v["url"]}\n  {v["date"]} | {v["caracteres"]} caractères | {v["sha256"]}')
            if not store.sources:
                print('Aucune source web enregistrée.')
            return 0
        if not args.cible.strip():
            p.error('Précise un sujet ou une URL.')
        if urlparse(args.cible).scheme in ('http', 'https'):
            urls = [args.cible]
        elif args.action in ('chercher', 'apprendre'):
            results = search_web(args.cible)
            urls = [s['url'] for s in results['sources']]
        else:
            p.error('lire et explorer attendent une URL HTTP(S).')
        depth = max(1, args.profondeur) if args.action == 'explorer' else args.profondeur
        if not collect(urls, store, args.pages, depth):
            return 1
        if args.action == 'apprendre':
            if args.dossier.resolve() != DEFAULT_STORE.resolve():
                raise ValueError('L’entraînement natif utilise cerveau/web ; ne pas combiner apprendre avec --dossier.')
            return subprocess.run([str(ROOT / 'cain'), 'entrainer-web', '--etapes', str(args.etapes)], cwd=ROOT).returncode
        return 0
    except (ValueError, OSError, RuntimeError) as e:
        print(f'Cain web : {e}', file=sys.stderr)
        return 1


if __name__ == '__main__':
    raise SystemExit(main())
