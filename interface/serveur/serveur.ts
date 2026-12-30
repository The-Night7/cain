// =========================================================
//  Serveur de l'interface de Cain (sur ton PC uniquement)
// ---------------------------------------------------------
//  - garde ./cain serveur ouvert et lui transmet tes messages ;
//  - écrit tes corrections dans parole/apprises.tsv (le fichier
//    que l'entraînement de nuit apprend déjà) ;
//  - lance les apprentissages et la collecte web, en direct ;
//  - n'écoute que sur 127.0.0.1 : rien n'est ouvert au réseau.
// =========================================================
import { spawn, type ChildProcessWithoutNullStreams } from "node:child_process";
import { createReadStream, existsSync, promises as fs } from "node:fs";
import { createServer, type IncomingMessage, type ServerResponse } from "node:http";
import path from "node:path";
import { createInterface } from "node:readline";
import { fileURLToPath } from "node:url";

const ICI = path.dirname(fileURLToPath(import.meta.url));
const RACINE = path.resolve(ICI, "../../..");            // interface/dist/serveur -> dépôt cain
const CLIENT = path.resolve(ICI, "../client");
const CAIN = path.join(RACINE, "cain");
const CORRECTIONS = path.join(RACINE, "parole", "apprises.tsv");
const SOURCES = path.join(RACINE, "cerveau", "web", "sources.json");
const HOTE = "127.0.0.1";

function option(nom: string, defaut: string): string {
  const i = process.argv.indexOf(nom);
  return i >= 0 && process.argv[i + 1] ? process.argv[i + 1] : defaut;
}
const PORT = Number(option("--port", "4747"));

// ---------------------------------------------------------
// Le réseau : ./cain serveur, une requête à la fois
// ---------------------------------------------------------
type Info = { chemin: string; parametres: number; etape: number; contexte: number };
type Candidat = { texte: string; score: number };

const echapper = (s: string) => s.replace(/\\/g, "\\\\").replace(/\t/g, "\\t").replace(/\n/g, "\\n").replace(/\r/g, "\\r");
const desechapper = (s: string) =>
  s.replace(/\\(.)/g, (_, c: string) => (c === "t" ? "\t" : c === "n" ? "\n" : c === "r" ? "\r" : c));

class Reseau {
  private proc: ChildProcessWithoutNullStreams | null = null;
  private lignes: string[] = [];
  private attente: ((ligne: string | null) => void) | null = null;
  private file: Promise<unknown> = Promise.resolve();
  info: Info | null = null;
  erreur = "";

  private demarrer(): void {
    const proc = spawn(CAIN, ["serveur"], { cwd: RACINE, env: { ...process.env, OMP_NUM_THREADS: process.env.OMP_NUM_THREADS ?? "4" } });
    this.proc = proc;
    this.lignes = [];
    createInterface({ input: proc.stdout }).on("line", (l) => {
      if (this.attente) { const a = this.attente; this.attente = null; a(l); } else this.lignes.push(l);
    });
    proc.stderr.on("data", (d) => process.stderr.write(d));
    proc.on("exit", () => {
      if (this.proc === proc) this.proc = null;
      if (this.attente) { const a = this.attente; this.attente = null; a(null); }
    });
    proc.on("error", (e) => { this.erreur = `Impossible de lancer ./cain : ${e.message}. As-tu fait make ?`; });
  }

  private lire(): Promise<string> {
    const l = this.lignes.shift();
    if (l !== undefined) return Promise.resolve(l);
    return new Promise((ok, ko) => {
      this.attente = (ligne) => (ligne === null ? ko(new Error(this.erreur || "Le réseau s'est arrêté.")) : ok(ligne));
    });
  }

  private static lireInfo(champs: string[]): Info {
    return { chemin: champs[1], parametres: Number(champs[2]), etape: Number(champs[3]), contexte: Number(champs[4]) };
  }

  // Les requêtes passent une par une : le réseau ne traite qu'une ligne à la fois.
  private enFile<T>(travail: () => Promise<T>): Promise<T> {
    const suite = this.file.then(travail, travail);
    this.file = suite.catch(() => undefined);
    return suite;
  }

  private async pret(): Promise<void> {
    if (this.proc) return;
    this.erreur = "";
    this.demarrer();
    const premiere = await this.lire();
    if (premiere !== "PRET") throw new Error(premiere.startsWith("ERREUR\t") ? premiere.slice(7) : "Réponse inattendue du réseau.");
    this.info = Reseau.lireInfo((await this.lire()).split("\t"));
  }

  private envoyer(champs: string[]): void {
    this.proc!.stdin.write(champs.map(echapper).join("\t") + "\n");
  }

  etat(): Promise<Info> {
    return this.enFile(async () => { await this.pret(); return this.info!; });
  }

  recharger(): Promise<Info> {
    return this.enFile(async () => {
      await this.pret();
      this.envoyer(["RECHARGER"]);
      const champs = (await this.lire()).split("\t");
      if (champs[0] !== "OK") throw new Error(champs[1] ?? "Rechargement impossible.");
      return (this.info = Reseau.lireInfo(champs));
    });
  }

  repondre(historique: { q: string; r: string }[], question: string, temperature: number, candidats: number) {
    return this.enFile(async () => {
      await this.pret();
      this.envoyer(["REPONDRE", String(temperature), String(candidats), ...historique.flatMap((t) => [t.q, t.r]), question]);
      const liste: Candidat[] = [];
      for (;;) {
        const champs = (await this.lire()).split("\t");
        if (champs[0] === "CANDIDAT") liste.push({ score: Number(champs[1]), texte: desechapper(champs.slice(2).join("\t")) });
        else if (champs[0] === "FIN") return { candidats: liste, retires: Number(champs[1]) };
        else throw new Error(champs[1] ?? "Réponse inattendue du réseau.");
      }
    });
  }

  calcul(expression: string) {
    return this.enFile(async () => {
      await this.pret();
      this.envoyer(["CALCUL", expression]);
      const champs = (await this.lire()).split("\t");
      if (champs[0] !== "OK") throw new Error(champs[1] ?? "Calcul impossible.");
      return { ok: champs[1] === "1", resultat: desechapper(champs.slice(2).join("\t")) };
    });
  }
}
const reseau = new Reseau();

// ---------------------------------------------------------
// Tes corrections : parole/apprises.tsv
// ---------------------------------------------------------
// Même format que parole/conversations_bot.py : « question<TAB>réponse », triées, sans doublon.
type Correction = { q: string; r: string };
const net = (t: string) => t.split(/\s+/).filter(Boolean).join(" ");
const ligneDe = (c: Correction) => `${net(c.q)}\t${net(c.r)}`;

async function lireCorrections(fichier = CORRECTIONS): Promise<string[]> {
  try {
    return (await fs.readFile(fichier, "utf8")).split("\n").filter((l) => l.includes("\t") && !l.startsWith("#"));
  } catch { return []; }
}

async function ecrireCorrections(lignes: Iterable<string>): Promise<void> {
  const tout = [...new Set(lignes)].sort();
  await fs.mkdir(path.dirname(CORRECTIONS), { recursive: true });
  const tmp = CORRECTIONS + ".tmp";
  await fs.writeFile(tmp, tout.length ? tout.join("\n") + "\n" : "", "utf8");
  await fs.rename(tmp, CORRECTIONS);
}

const enCorrections = (lignes: string[]): Correction[] =>
  lignes.map((l) => { const i = l.indexOf("\t"); return { q: l.slice(0, i), r: l.slice(i + 1) }; });

// ---------------------------------------------------------
// Commandes longues (apprentissage, web, envoi) : une à la fois, en direct
// ---------------------------------------------------------
let tache: { nom: string; proc: ChildProcessWithoutNullStreams | null } | null = null;
const SANS_COULEURS = /\x1b\[[0-9;]*m/g;

function executer(cmd: string, args: string[], sortie: (texte: string) => void): Promise<number> {
  return new Promise((ok) => {
    const proc = spawn(cmd, args, { cwd: RACINE, env: { ...process.env, PYTHONUNBUFFERED: "1" } });
    if (tache) tache.proc = proc;
    const ecrire = (d: Buffer) => sortie(d.toString("utf8").replace(SANS_COULEURS, "").replace(/\r(?!\n)/g, "\n"));
    proc.stdout.on("data", ecrire);
    proc.stderr.on("data", ecrire);
    proc.on("error", (e) => { sortie(`Impossible de lancer ${cmd} : ${e.message}\n`); ok(127); });
    proc.on("close", (code) => ok(code ?? 1));
  });
}

// La réponse HTTP est un texte envoyé au fil de l'eau, terminé par « \n␄code ».
async function tacheEnDirect(res: ServerResponse, nom: string, etapes: (sortie: (t: string) => void) => Promise<number>) {
  if (tache) return json(res, 409, { erreur: `Une autre tâche est en cours : ${tache.nom}.` });
  tache = { nom, proc: null };
  res.writeHead(200, { "Content-Type": "text/plain; charset=utf-8", "Cache-Control": "no-store", "X-Content-Type-Options": "nosniff" });
  const sortie = (t: string) => { if (!res.writableEnded) res.write(t); };
  let code = 1;
  try { code = await etapes(sortie); }
  catch (e) { sortie(`\n${(e as Error).message}\n`); }
  finally { tache = null; }
  res.end(`\n\u0004${code}`);
}

function gitSilencieux(...args: string[]): Promise<number> {
  return new Promise((ok) => {
    const p = spawn("git", ["-C", RACINE, ...args], { stdio: "ignore" });
    p.on("error", () => ok(127));
    p.on("close", (c) => ok(c ?? 1));
  });
}

async function envoyerSurGitHub(sortie: (t: string) => void): Promise<number> {
  const git = (...a: string[]) => executer("git", ["-C", RACINE, ...a], sortie);
  const locales = await lireCorrections();
  if (!locales.length) { sortie("Aucune correction à envoyer.\n"); return 0; }
  // Le fichier est mis de côté (copie de secours), GitHub est récupéré, puis les deux sont réunis :
  // jamais de conflit sur ce fichier, et aucune correction perdue.
  const secours = CORRECTIONS + ".avant-envoi";
  await fs.copyFile(CORRECTIONS, secours);
  const suivi = (await gitSilencieux("ls-files", "--error-unmatch", "parole/apprises.tsv")) === 0;
  if (suivi) await gitSilencieux("checkout", "--", "parole/apprises.tsv");
  else await fs.rm(CORRECTIONS, { force: true });
  sortie("Récupération de GitHub…\n");
  let code = await git("pull", "--rebase", "--autostash", "-q", "origin", "main");
  await ecrireCorrections([...(await lireCorrections()), ...locales]);
  await fs.rm(secours, { force: true });
  if (code) { sortie("\nRécupération impossible : tes corrections restent sur ton PC, rien n'est perdu.\n"); return code; }
  const total = (await lireCorrections()).length;
  if (await git("add", "parole/apprises.tsv")) return 1;
  if ((await gitSilencieux("diff", "--cached", "--quiet", "--", "parole/apprises.tsv")) !== 0) {
    code = await git("commit", "-q", "-m", `Parole : ${total} réponses corrigées à apprendre`, "--", "parole/apprises.tsv");
    if (code) return code;
  }
  sortie("Envoi…\n");
  code = await git("push", "-q", "origin", "HEAD:main");
  sortie(code ? "\nEnvoi raté : le commit reste sur ton PC, réessaie plus tard.\n"
              : `\nEnvoyé : ${total} correction(s) sur GitHub. L'entraînement de nuit les apprendra.\n`);
  return code;
}

async function correctionsNonEnvoyees(): Promise<number> {
  const montrer = (ref: string) => new Promise<string[] | null>((ok) => {
    const p = spawn("git", ["-C", RACINE, "show", `${ref}:parole/apprises.tsv`]);
    let s = "";
    p.stdout.on("data", (d) => (s += d));
    p.on("error", () => ok(null));
    p.on("close", (c) => ok(c === 0 ? s.split("\n").filter((l) => l.includes("\t")) : c === 128 ? [] : null));
  });
  const distantes = await montrer("origin/main");
  if (distantes === null) return -1;
  const connues = new Set(distantes);
  return (await lireCorrections()).filter((l) => !connues.has(l)).length;
}

// ---------------------------------------------------------
// HTTP
// ---------------------------------------------------------
function json(res: ServerResponse, statut: number, corps: unknown): void {
  res.writeHead(statut, { "Content-Type": "application/json; charset=utf-8", "Cache-Control": "no-store" });
  res.end(JSON.stringify(corps));
}

async function lireCorps(req: IncomingMessage): Promise<Record<string, unknown>> {
  let taille = 0;
  const morceaux: Buffer[] = [];
  for await (const m of req) {
    taille += (m as Buffer).length;
    if (taille > 1_000_000) throw new Error("Requête trop grande.");
    morceaux.push(m as Buffer);
  }
  const texte = Buffer.concat(morceaux).toString("utf8");
  const valeur: unknown = texte ? JSON.parse(texte) : {};
  if (!valeur || typeof valeur !== "object" || Array.isArray(valeur)) throw new Error("JSON attendu.");
  return valeur as Record<string, unknown>;
}

function texte(v: unknown, nom: string, max = 4000): string {
  if (typeof v !== "string" || !net(v)) throw new Error(`« ${nom} » est vide.`);
  if (v.length > max) throw new Error(`« ${nom} » est trop long (${max} caractères au plus).`);
  return v.trim();
}
function entier(v: unknown, min: number, max: number, defaut: number): number {
  const n = Math.round(Number(v ?? defaut));
  if (!Number.isFinite(n) || n < min || n > max) throw new Error(`Nombre attendu entre ${min} et ${max}.`);
  return n;
}

// Seule une page servie par ce serveur peut l'utiliser : protège contre les autres sites ouverts dans le navigateur.
function origineSure(req: IncomingMessage): boolean {
  const permis = [`127.0.0.1:${PORT}`, `localhost:${PORT}`, `[::1]:${PORT}`, "127.0.0.1:5173", "localhost:5173"];
  if (!permis.includes(req.headers.host ?? "")) return false;
  const origine = req.headers.origin;
  if (!origine) return req.method === "GET";
  try { return permis.includes(new URL(origine).host); } catch { return false; }
}

const TYPES: Record<string, string> = {
  ".html": "text/html; charset=utf-8", ".js": "text/javascript; charset=utf-8", ".css": "text/css; charset=utf-8",
  ".svg": "image/svg+xml", ".png": "image/png", ".ico": "image/x-icon", ".woff2": "font/woff2",
};

async function fichierStatique(req: IncomingMessage, res: ServerResponse, chemin: string) {
  let cible = path.normalize(path.join(CLIENT, decodeURIComponent(chemin)));
  if (!cible.startsWith(CLIENT)) { res.writeHead(403).end(); return; }
  try { if ((await fs.stat(cible)).isDirectory()) cible = path.join(cible, "index.html"); }
  catch { cible = path.join(CLIENT, "index.html"); }
  if (!existsSync(cible)) { res.writeHead(404).end("Interface non construite : lance make interface."); return; }
  res.writeHead(200, {
    "Content-Type": TYPES[path.extname(cible)] ?? "application/octet-stream",
    "Cache-Control": cible.includes(`${path.sep}assets${path.sep}`) ? "public, max-age=31536000, immutable" : "no-cache",
    "Content-Security-Policy": "default-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data:",
    "X-Content-Type-Options": "nosniff",
  });
  if (req.method === "HEAD") { res.end(); return; }
  createReadStream(cible).pipe(res);
}

async function api(req: IncomingMessage, res: ServerResponse, route: string) {
  const m = req.method;
  const corps = m === "POST" || m === "DELETE" ? await lireCorps(req) : {};

  if (m === "GET" && route === "/api/etat") {
    let cerveau: Info | null = null, erreur = "";
    try { cerveau = await reseau.etat(); } catch (e) { erreur = (e as Error).message; }
    let sources = 0;
    try { sources = Object.keys(JSON.parse(await fs.readFile(SOURCES, "utf8"))).length; } catch { /* aucune */ }
    return json(res, 200, {
      cerveau, erreur, tache: tache?.nom ?? null, sources,
      corrections: (await lireCorrections()).length, nonEnvoyees: await correctionsNonEnvoyees(),
    });
  }
  if (m === "POST" && route === "/api/repondre") {
    const historique = Array.isArray(corps.historique) ? corps.historique.slice(-64) : [];
    const tours = historique.map((t: { q?: unknown; r?: unknown }) => ({ q: texte(t?.q, "question"), r: texte(t?.r, "réponse") }));
    const temperature = Number(corps.temperature ?? 0.6);
    if (!(temperature >= 0.1 && temperature <= 2)) throw new Error("Température entre 0,1 et 2.");
    return json(res, 200, await reseau.repondre(tours, texte(corps.question, "question"), temperature, entier(corps.candidats, 1, 4, 3)));
  }
  if (m === "POST" && route === "/api/calcul") return json(res, 200, await reseau.calcul(texte(corps.expression, "expression", 1000)));

  if (m === "GET" && route === "/api/corrections") return json(res, 200, enCorrections(await lireCorrections()));
  if (m === "POST" && route === "/api/corrections") {
    const nouvelle = ligneDe({ q: texte(corps.question, "question"), r: texte(corps.reponse, "réponse") });
    const lignes = await lireCorrections();
    const deja = lignes.includes(nouvelle);
    if (!deja) await ecrireCorrections([...lignes, nouvelle]);
    return json(res, 200, { ajoutee: !deja, total: lignes.length + (deja ? 0 : 1) });
  }
  if (m === "DELETE" && route === "/api/corrections") {
    const cible = ligneDe({ q: texte(corps.question, "question"), r: texte(corps.reponse, "réponse") });
    const lignes = await lireCorrections();
    await ecrireCorrections(lignes.filter((l) => l !== cible));
    return json(res, 200, { total: lignes.filter((l) => l !== cible).length });
  }

  if (m === "GET" && route === "/api/sources") {
    try {
      const brut = JSON.parse(await fs.readFile(SOURCES, "utf8")) as Record<string, { url: string; date: string; caracteres: number; format?: string }>;
      return json(res, 200, Object.values(brut).map((s) => ({ url: s.url, date: s.date, caracteres: s.caracteres, format: s.format ?? "" }))
        .sort((a, b) => b.date.localeCompare(a.date)));
    } catch { return json(res, 200, []); }
  }

  if (m === "POST" && route === "/api/arreter") {
    if (tache?.proc) tache.proc.kill("SIGINT");
    return json(res, 200, { arrete: !!tache });
  }
  if (m === "POST" && route === "/api/apprendre") {
    const etapes = entier(corps.etapes, 1, 2000, 30);
    return tacheEnDirect(res, "apprendre tes corrections", async (sortie) => {
      const code = await executer(CAIN, ["apprendre-corrections", "--etapes", String(etapes)], sortie);
      if (!code) { const i = await reseau.recharger(); sortie(`\nCerveau chargé dans la discussion : ${i.chemin} (étape ${i.etape}).\n`); }
      return code;
    });
  }
  if (m === "POST" && route === "/api/web/chercher") {
    const sujet = texte(corps.sujet, "sujet", 300), pages = entier(corps.pages, 1, 10, 3);
    return tacheEnDirect(res, "recherche web", (sortie) => executer(CAIN, ["web", "chercher", sujet, "--pages", String(pages)], sortie));
  }
  if (m === "POST" && route === "/api/web/lire") {
    const url = texte(corps.url, "adresse", 2048);
    if (!/^https?:\/\//i.test(url)) throw new Error("L'adresse doit commencer par http:// ou https://.");
    return tacheEnDirect(res, "lecture d'une page", (sortie) => executer(CAIN, ["web", "lire", url], sortie));
  }
  if (m === "POST" && route === "/api/web/apprendre") {
    const etapes = entier(corps.etapes, 1, 2000, 20);
    return tacheEnDirect(res, "apprendre les textes web", async (sortie) => {
      const code = await executer(CAIN, ["entrainer-web", "--etapes", String(etapes)], sortie);
      if (!code) { const i = await reseau.recharger(); sortie(`\nCerveau chargé dans la discussion : ${i.chemin} (étape ${i.etape}).\n`); }
      return code;
    });
  }
  if (m === "POST" && route === "/api/envoyer") return tacheEnDirect(res, "envoi sur GitHub", envoyerSurGitHub);

  json(res, 404, { erreur: "Route inconnue." });
}

const serveur = createServer(async (req, res) => {
  const route = new URL(req.url ?? "/", "http://x").pathname;
  if (!origineSure(req)) return json(res, 403, { erreur: "Origine refusée." });
  if (!route.startsWith("/api/")) {
    if (req.method !== "GET" && req.method !== "HEAD") return json(res, 405, { erreur: "Méthode refusée." });
    return fichierStatique(req, res, route);
  }
  try { await api(req, res, route); }
  catch (e) {
    if (res.headersSent) { res.end(); return; }
    json(res, 400, { erreur: (e as Error).message });
  }
});

if (!existsSync(CAIN)) {
  console.error(`./cain introuvable dans ${RACINE} : lance make d'abord.`);
  process.exit(1);
}
serveur.listen(PORT, HOTE, () => {
  console.log(`Interface de Cain : http://${HOTE}:${PORT}  (Ctrl+C pour arrêter)`);
  reseau.etat().then(
    (i) => console.log(`Cerveau : ${i.chemin}, étape ${i.etape}, ${(i.parametres / 1e6).toFixed(1)} M de paramètres.`),
    (e: Error) => console.error(`Cerveau : ${e.message}`),
  );
});
serveur.on("error", (e: NodeJS.ErrnoException) => {
  console.error(e.code === "EADDRINUSE" ? `Le port ${PORT} est déjà pris : ./cain interface --port 4848` : e.message);
  process.exit(1);
});
process.on("SIGINT", () => { console.log("\nAu revoir !"); process.exit(0); });
