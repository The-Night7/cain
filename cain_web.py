"""Outils Internet et calcul de Cain. Aucun accès au shell ou aux fichiers."""
from __future__ import annotations

import ast
import ipaddress
import math
import operator
import os
import socket
import subprocess
import sys
import json
from pathlib import Path
from html.parser import HTMLParser
from urllib.parse import urlparse
from urllib.request import HTTPRedirectHandler, Request, build_opener

USER_AGENT = 'Cain/7 (assistant personnel; lecture de pages publiques)'
MAX_DOWNLOAD = 2_000_000


def public_url(url: str) -> str:
    if not isinstance(url, str) or len(url) > 2048:
        raise ValueError('Adresse trop longue ou invalide.')
    p = urlparse(url)
    if p.scheme not in ('http', 'https') or not p.hostname or p.username or p.password:
        raise ValueError('Seules les pages HTTP(S) publiques sans identifiants sont acceptées.')
    if p.port not in (None, 80, 443):
        raise ValueError('Port non autorisé pour une page web.')
    addresses = socket.getaddrinfo(p.hostname, p.port or (443 if p.scheme == 'https' else 80), type=socket.SOCK_STREAM)
    if not addresses or any(not ipaddress.ip_address(a[4][0]).is_global for a in addresses):
        raise ValueError('Adresse locale, privée ou réservée refusée.')
    return url


class PublicRedirects(HTTPRedirectHandler):
    def redirect_request(self, req, fp, code, msg, headers, newurl):
        public_url(newurl)
        return super().redirect_request(req, fp, code, msg, headers, newurl)


class PageText(HTMLParser):
    HIDDEN = {'script', 'style', 'head', 'nav', 'footer', 'form', 'noscript', 'svg'}

    def __init__(self):
        super().__init__(convert_charrefs=True)
        self.parts = []
        self.hidden = []

    def handle_starttag(self, tag, attrs):
        if tag in self.HIDDEN:
            self.hidden.append(tag)
        if not self.hidden and tag in ('p', 'div', 'br', 'li', 'h1', 'h2', 'h3', 'article'):
            self.parts.append('\n')

    def handle_endtag(self, tag):
        if tag in self.hidden:
            i = len(self.hidden) - 1 - self.hidden[::-1].index(tag)
            del self.hidden[i:]
        if not self.hidden and tag in ('p', 'li', 'h1', 'h2', 'h3'):
            self.parts.append('\n')

    def handle_data(self, data):
        if not self.hidden:
            self.parts.append(data)

    def text(self):
        return '\n'.join(' '.join(line.split()) for line in ''.join(self.parts).splitlines() if line.strip())


def read_page(url: str) -> dict:
    public_url(url)
    req = Request(url, headers={'User-Agent': USER_AGENT, 'Accept': 'text/html,text/plain'})
    with build_opener(PublicRedirects()).open(req, timeout=18) as response:
        kind = response.headers.get_content_type()
        if kind not in ('text/html', 'application/xhtml+xml', 'text/plain'):
            raise ValueError(f'Format non lisible : {kind}. Seules les pages de texte sont prises en charge.')
        raw = response.read(MAX_DOWNLOAD + 1)
        if len(raw) > MAX_DOWNLOAD:
            raise ValueError('Page trop volumineuse (limite 2 Mo).')
        text = raw.decode(response.headers.get_content_charset() or 'utf-8', errors='replace')
        final_url = response.geturl()
    if kind != 'text/plain':
        parser = PageText()
        parser.feed(text)
        text = parser.text()
    if not text.strip():
        raise ValueError('La page ne contient pas de texte exploitable (JavaScript ou blocage possible).')
    return {'url': final_url, 'texte': text[:5500], 'tronque': len(text) > 5500}


def _search_web(query: str) -> dict:
    if not isinstance(query, str) or not query.strip() or len(query) > 500:
        raise ValueError('La recherche doit contenir entre 1 et 500 caractères.')
    try:
        from ddgs import DDGS
    except ImportError as e:
        raise RuntimeError('Recherche absente : lance make installer-assistant.') from e
    results = DDGS(proxy=os.environ.get('HTTPS_PROXY') or os.environ.get('https_proxy'), timeout=12).text(query, region='us-en', max_results=5, backend='auto')
    sources = []
    for r in results:
        url = r.get('href', '')
        if urlparse(url).scheme not in ('https', 'http'):
            continue
        sources.append({'titre': r.get('title', '')[:200], 'url': url, 'extrait': r.get('body', '')[:650]})
    if not sources:
        raise RuntimeError('Aucun résultat disponible. Le moteur peut être bloqué ; essaie une autre requête.')
    return {'requete': query, 'sources': sources, 'nature': 'extraits du moteur, pas le contenu complet des pages'}


def search_web(query: str) -> dict:
    if not isinstance(query, str) or not query.strip() or len(query) > 500:
        raise ValueError('La recherche doit contenir entre 1 et 500 caractères.')
    # Certains moteurs ignorent leur timeout ; isoler leurs threads borne l’attente totale.
    try:
        p = subprocess.run([sys.executable, str(Path(__file__).resolve()), '--search-worker', query],
                           capture_output=True, text=True, timeout=30)
    except subprocess.TimeoutExpired as e:
        raise RuntimeError('Recherche interrompue après 30 secondes : moteurs indisponibles. Essaie une requête plus courte.') from e
    if p.returncode:
        raise RuntimeError(p.stderr.strip()[-300:] or 'Recherche indisponible.')
    result = json.loads(p.stdout)
    if result.get('erreur'):
        raise RuntimeError(result['erreur'])
    return result


def calculate(expression: str) -> dict:
    if not isinstance(expression, str) or len(expression) > 300:
        raise ValueError('Expression trop longue ou invalide.')
    tree = ast.parse(expression, mode='eval')
    steps = []
    operations = {ast.Add: operator.add, ast.Sub: operator.sub, ast.Mult: operator.mul,
                  ast.Div: operator.truediv, ast.Pow: operator.pow, ast.Mod: operator.mod}

    def solve(node, depth=0):
        if depth > 16:
            raise ValueError('Expression trop complexe.')
        if isinstance(node, ast.Constant) and type(node.value) in (int, float):
            value = node.value
        elif isinstance(node, ast.UnaryOp) and isinstance(node.op, (ast.UAdd, ast.USub)):
            value = solve(node.operand, depth + 1) * (-1 if isinstance(node.op, ast.USub) else 1)
        elif isinstance(node, ast.BinOp) and type(node.op) in operations:
            a, b = solve(node.left, depth + 1), solve(node.right, depth + 1)
            if isinstance(node.op, ast.Pow) and abs(b) > 12:
                raise ValueError('Exposant trop grand (maximum absolu : 12).')
            value = operations[type(node.op)](a, b)
            steps.append(f'{a} {ast.unparse(node.op) or {ast.Add:"+",ast.Sub:"-",ast.Mult:"*",ast.Div:"/",ast.Pow:"**",ast.Mod:"%"}[type(node.op)]} {b} = {value}')
        else:
            raise ValueError('Utilise uniquement des nombres, +, -, *, /, %, ** et des parenthèses.')
        if type(value) not in (int, float) or not math.isfinite(value) or abs(value) > 1e100:
            raise ValueError('Résultat hors limites.')
        return value

    result = solve(tree.body)
    return {'expression': expression, 'resultat': result, 'operations': steps, 'precision': 'arithmétique numérique, pas algèbre symbolique'}


TOOLS = [
    {'type': 'function', 'function': {'name': 'rechercher_web', 'description': 'Recherche Internet : informations actuelles, sources, vérification de faits. Reformule la requête avec le sujet de la conversation.', 'parameters': {'type': 'object', 'properties': {'requete': {'type': 'string'}}, 'required': ['requete']}}},
    {'type': 'function', 'function': {'name': 'lire_page', 'description': 'Lit le texte d’une page HTTP(S) publique pour vérifier une source. Ne peut pas lire des fichiers ni le réseau local.', 'parameters': {'type': 'object', 'properties': {'url': {'type': 'string'}}, 'required': ['url']}}},
    {'type': 'function', 'function': {'name': 'calculer', 'description': 'Effectue réellement une opération arithmétique. Utilise cet outil pour les calculs.', 'parameters': {'type': 'object', 'properties': {'expression': {'type': 'string'}}, 'required': ['expression']}}},
]


def execute_tool(name: str, arguments: dict, web: bool = True) -> dict:
    try:
        if not isinstance(arguments, dict):
            raise ValueError('Arguments invalides.')
        if name == 'calculer' and set(arguments) == {'expression'}:
            return calculate(arguments['expression'])
        if not web:
            raise ValueError('Accès Internet désactivé par l’utilisateur.')
        if name == 'rechercher_web' and set(arguments) == {'requete'}:
            return search_web(arguments['requete'])
        if name == 'lire_page' and set(arguments) == {'url'}:
            return read_page(arguments['url'])
        raise ValueError('Outil inconnu ou arguments invalides.')
    except Exception as e:
        return {'erreur': str(e)[:400], 'outil': name}


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == '--search-worker':
        try:
            print(json.dumps(_search_web(sys.argv[2]), ensure_ascii=False))
        except Exception as e:
            print(json.dumps({'erreur': str(e)[:300]}, ensure_ascii=False))
    else:
        raise SystemExit('Ce module est appelé par Cain.')
