// =========================================================
//  Interface de Cain : discussion, corrections, apprentissage
// ---------------------------------------------------------
//  Les conversations restent dans ce navigateur (localStorage).
//  Les corrections vont dans parole/apprises.tsv, via le serveur.
// =========================================================

type Candidat = { texte: string; score: number };
type Statut = "neutre" | "validee" | "corrigee";
type Echange = {
  id: string;
  question: string;
  candidats: Candidat[];
  choisi: number;
  reponse: string;
  statut: Statut;
  calcul?: boolean;
  retires?: number;
  erreur?: string;
};
type Conversation = { id: string; titre: string; date: number; echanges: Echange[] };
type Etat = {
  cerveau: { chemin: string; parametres: number; etape: number; contexte: number } | null;
  erreur: string;
  tache: string | null;
  sources: number;
  corrections: number;
  nonEnvoyees: number;
};

// ---------- Outils ----------
const $ = <T extends HTMLElement = HTMLElement>(id: string) => document.getElementById(id) as T;
const id = () => Math.random().toString(36).slice(2, 10) + Date.now().toString(36);

function el<K extends keyof HTMLElementTagNameMap>(
  tag: K,
  attrs: Record<string, string | boolean | ((e: Event) => void)> = {},
  ...enfants: (Node | string | null | false)[]
): HTMLElementTagNameMap[K] {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) {
    if (typeof v === "function") e.addEventListener(k.replace(/^on/, ""), v);
    else if (v === true) e.setAttribute(k, "");
    else if (v !== false) e.setAttribute(k, v);
  }
  for (const c of enfants) if (c !== null && c !== false) e.append(c);
  return e;
}

const ICONES: Record<string, string> = {
  valider: '<path d="M5 12.5 10 17 19 7"/>',
  corriger: '<path d="M4 20h4L19 9l-4-4L4 16zM13 7l4 4"/>',
  autres: '<path d="M4 7h16M4 12h16M4 17h10"/>',
  regenerer: '<path d="M20 11a8 8 0 1 0-2.3 5.7M20 5v6h-6"/>',
  copier: '<rect x="8" y="8" width="12" height="12" rx="2"/><path d="M16 8V5a1 1 0 0 0-1-1H5a1 1 0 0 0-1 1v10a1 1 0 0 0 1 1h3"/>',
  supprimer: '<path d="M6 6l12 12M18 6 6 18"/>',
};
function icone(nom: string): SVGSVGElement {
  const s = document.createElementNS("http://www.w3.org/2000/svg", "svg");
  s.setAttribute("viewBox", "0 0 24 24");
  s.innerHTML = ICONES[nom];
  return s;
}

let minuteurToast = 0;
function toast(message: string, erreur = false): void {
  const t = $("toast");
  t.textContent = message;
  t.className = "toast visible" + (erreur ? " erreur" : "");
  clearTimeout(minuteurToast);
  minuteurToast = window.setTimeout(() => (t.className = "toast"), erreur ? 5000 : 2600);
}

// ---------- En ligne (interface.myriota.fr) ----------
// Sans serveur local, Cain répond avec le cerveau de parole du bot (même réseau, mis à jour chaque nuit) :
// les appels passent par /api/cain (redirigé vers le bot par vercel.json), avec ta clé (lien /web du bot).
const EN_LIGNE = !["localhost", "127.0.0.1", "[::1]"].includes(location.hostname);
const CLE_STOCKAGE = "cain_cle";
if (EN_LIGNE && location.hash.length > 20) { localStorage.setItem(CLE_STOCKAGE, location.hash.slice(1)); history.replaceState(null, "", location.pathname); }
const ids = new Map<string, string>();                     // réponse donnée -> identifiant de l'échange chez le bot (pour corriger)

async function bot<T>(corps: Record<string, unknown>): Promise<T> {
  const cle = localStorage.getItem(CLE_STOCKAGE) ?? "";
  if (!cle) throw new Error("Clé absente : envoie /web au bot sur Telegram et ouvre le lien qu'il te donne.");
  const r = await fetch("/api/cain", { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify({ cle, ...corps }) });
  const d = await r.json().catch(() => ({ erreur: `Réponse illisible du bot (${r.status}).` }));
  if (!r.ok) throw new Error((d as { erreur?: string }).erreur ?? `Erreur ${r.status}`);
  return d as T;
}

async function appelEnLigne(url: string, methode: string, corps?: Record<string, unknown>): Promise<unknown> {
  if (url === "/api/etat") {
    const e = await bot<{ etape: number; corrections: number }>({ action: "etat" });
    return { cerveau: { chemin: "cerveau de parole en ligne", parametres: 0, etape: e.etape, contexte: 0 }, erreur: "", tache: null, sources: 0, corrections: e.corrections, nonEnvoyees: 0 };
  }
  if (url === "/api/repondre") {
    const h = (corps?.historique as { q: string; r: string }[] | undefined) ?? [];
    const r = await bot<{ reponse: string; id: string }>({ action: "parle", question: corps?.question, echanges: h.slice(-3).map((t) => [t.q, t.r]) });
    ids.set(r.reponse, r.id);
    return { candidats: [{ texte: r.reponse, score: 0 }], retires: 0 };
  }
  if (url === "/api/corrections" && methode === "GET") return (await bot<{ corrections: { q: string; r: string }[] }>({ action: "corrections" })).corrections;
  if (url === "/api/corrections" && methode === "POST") return bot({ action: "ajoute", question: corps?.question, reponse: corps?.reponse });
  if (url === "/api/corrections" && methode === "DELETE") return bot({ action: "retire", question: corps?.question, reponse: corps?.reponse });
  if (url === "/api/sources") return [];
  if (url === "/api/calcul") throw new Error("Le calcul est sur ton PC (./cain interface) ou dans le bot : /calcul.");
  throw new Error("Disponible seulement sur ton PC : ./cain interface.");
}

async function appel<T>(url: string, methode = "GET", corps?: unknown): Promise<T> {
  if (EN_LIGNE) return appelEnLigne(url, methode, corps as Record<string, unknown> | undefined) as Promise<T>;
  const r = await fetch(url, {
    method: methode,
    headers: corps === undefined ? {} : { "Content-Type": "application/json" },
    body: corps === undefined ? undefined : JSON.stringify(corps),
  });
  const donnees = await r.json().catch(() => ({ erreur: `Réponse illisible du serveur (${r.status}).` }));
  if (!r.ok) throw new Error((donnees as { erreur?: string }).erreur ?? `Erreur ${r.status}`);
  return donnees as T;
}

// Tâche longue : le texte arrive au fil de l'eau, la dernière ligne est « ␄code ».
let tacheEnCours = false;
async function lancerTache(url: string, corps: unknown, journal: HTMLElement): Promise<{ code: number; texte: string }> {
  if (tacheEnCours) throw new Error("Une tâche est déjà en cours.");
  tacheEnCours = true;
  majBoutonsTaches();
  journal.classList.remove("cache");
  journal.textContent = "";
  try {
    const r = await fetch(url, { method: "POST", headers: { "Content-Type": "application/json" }, body: JSON.stringify(corps) });
    if (!r.ok || !r.body) {
      const d = await r.json().catch(() => ({}));
      throw new Error((d as { erreur?: string }).erreur ?? `Erreur ${r.status}`);
    }
    const lecteur = r.body.getReader();
    const decodeur = new TextDecoder();
    let tout = "";
    for (;;) {
      const { value, done } = await lecteur.read();
      if (done) break;
      tout += decodeur.decode(value, { stream: true });
      journal.textContent = tout.replace(/\n?\u0004-?\d*$/, "");
      journal.scrollTop = journal.scrollHeight;
    }
    const i = tout.lastIndexOf("\u0004");
    const code = i >= 0 ? Number(tout.slice(i + 1)) : 1;
    return { code, texte: i >= 0 ? tout.slice(0, i) : tout };
  } finally {
    tacheEnCours = false;
    majBoutonsTaches();
    rafraichirEtat();
  }
}

function majBoutonsTaches(): void {
  for (const b of document.querySelectorAll<HTMLButtonElement>("#bouton-apprendre, #bouton-apprendre-web, #bouton-envoyer-github, #form-chercher button, #form-lire button"))
    b.disabled = tacheEnCours;
  $("bouton-arreter").classList.toggle("cache", !tacheEnCours);
}

// ---------- Conversations (localStorage) ----------
const CLE = "cain.conversations";
let conversations: Conversation[] = [];
try { conversations = JSON.parse(localStorage.getItem(CLE) ?? "[]"); } catch { conversations = []; }
let courante: Conversation | null = null;
const sauver = () => localStorage.setItem(CLE, JSON.stringify(conversations.filter((c) => c.echanges.length)));

function nouvelleConversation(): void {
  courante = { id: id(), titre: "Nouvelle conversation", date: Date.now(), echanges: [] };
  afficherConversation();
  $("message").focus();
}

function ouvrir(c: Conversation): void {
  courante = c;
  afficherConversation();
}

function afficherListe(): void {
  const ul = $("liste-conversations");
  ul.replaceChildren();
  const triees = [...conversations].sort((a, b) => b.date - a.date);
  for (const c of triees) {
    const supprimer = el("button", { title: "Supprimer", "aria-label": "Supprimer la conversation", onclick: (e: Event) => {
      e.stopPropagation();
      if (!confirm(`Supprimer « ${c.titre} » ?`)) return;
      conversations = conversations.filter((x) => x !== c);
      sauver();
      if (courante === c) nouvelleConversation(); else afficherListe();
    } }, icone("supprimer"));
    ul.append(el("li", { class: c === courante ? "actif" : "", onclick: () => ouvrir(c) }, el("span", {}, c.titre), supprimer));
  }
  if (!triees.length) ul.append(el("li", { class: "vide" }, "Aucune conversation"));
}

// ---------- Discussion ----------
const fil = $("fil");

function afficherConversation(): void {
  $("titre-conversation").textContent = courante!.titre;
  fil.replaceChildren();
  if (!courante!.echanges.length) fil.append(accueil);
  for (const e of courante!.echanges) afficherEchange(e);
  afficherListe();
  fil.scrollTop = fil.scrollHeight;
}
const accueil = $("accueil");

function historiqueAvant(e: Echange): { q: string; r: string }[] {
  const liste = courante!.echanges;
  return liste.slice(0, liste.indexOf(e)).filter((x) => x.reponse && !x.erreur).map((x) => ({ q: x.question, r: x.reponse }));
}

function bloc(e: Echange): HTMLElement {
  return document.querySelector<HTMLElement>(`[data-echange="${e.id}"]`)!;
}

function afficherEchange(e: Echange, nouveau = false): void {
  const groupe = el("div", { "data-echange": e.id, class: nouveau ? "apparait" : "" });
  fil.append(groupe);
  dessinerEchange(e, groupe);
}

function dessinerEchange(e: Echange, groupe: HTMLElement = bloc(e)): void {
  groupe.replaceChildren(el("div", { class: "message moi" }, el("div", { class: "bulle-moi" }, e.question)));
  const corps = el("div", { class: "corps-cain" });
  groupe.append(el("div", { class: "message" }, el("span", { class: "logo avatar" }, "C"), corps));

  if (!e.reponse && !e.erreur) {
    corps.append(el("div", { class: "reflechit", "aria-label": "Cain réfléchit" }, el("i"), el("i"), el("i")));
    return;
  }
  if (e.retires) corps.append(el("p", { class: "info-retire" }, `${e.retires} ancien(s) échange(s) retiré(s) du contexte : Cain ne voit que la fin de la conversation.`));
  if (e.erreur) { corps.append(el("div", { class: "texte-cain" }, `⚠ ${e.erreur}`)); return; }
  corps.append(el("div", { class: "texte-cain" + (e.calcul ? " calcul" : "") }, e.reponse));
  if (e.calcul) return;

  if (e.statut === "validee") corps.append(el("span", { class: "etiquette verte" }, icone("valider"), "Bonne réponse retenue"));
  if (e.statut === "corrigee") corps.append(el("span", { class: "etiquette violette" }, icone("corriger"), "Ta correction, retenue"));

  const actions = el("div", { class: "actions" });
  const autres = e.candidats.length - 1;
  actions.append(
    el("button", { class: "action" + (e.statut === "validee" ? " fait" : ""), disabled: e.statut !== "neutre",
      title: "Cain apprendra à répondre ça", onclick: () => valider(e) }, icone("valider"), "Bonne réponse"),
    el("button", { class: "action", title: "Écrire la réponse que Cain aurait dû donner", onclick: () => ouvrirEditeur(e, corps) },
      icone("corriger"), "Corriger"),
  );
  if (autres > 0)
    actions.append(el("button", { class: "action", onclick: () => basculerPropositions(e, corps) }, icone("autres"),
      `${autres} autre${autres > 1 ? "s" : ""} proposition${autres > 1 ? "s" : ""}`));
  if (courante!.echanges.at(-1) === e)
    actions.append(el("button", { class: "action", title: "Demander d'autres réponses", onclick: () => demander(e) }, icone("regenerer"), "Régénérer"));
  actions.append(el("button", { class: "action", title: "Copier", onclick: () => {
    navigator.clipboard.writeText(e.reponse).then(() => toast("Copié."), () => toast("Copie impossible.", true));
  } }, icone("copier")));
  corps.append(actions);
}

async function ajouterCorrection(question: string, reponse: string): Promise<void> {
  const r = await appel<{ ajoutee: boolean; total: number }>("/api/corrections", "POST", { question, reponse });
  $("nb-corrections").textContent = String(r.total);
  toast(r.ajoutee ? "Retenue : Cain l'apprendra." : "Déjà dans tes corrections.");
  rafraichirEtat();
}

async function valider(e: Echange): Promise<void> {
  try {
    await ajouterCorrection(e.question, e.reponse);
    e.statut = "validee";
    sauver();
    dessinerEchange(e);
  } catch (err) { toast((err as Error).message, true); }
}

function ouvrirEditeur(e: Echange, corps: HTMLElement): void {
  corps.querySelector(".editeur")?.remove();
  const zone = el("textarea", { rows: "4", maxlength: "4000" }) as HTMLTextAreaElement;
  zone.value = e.reponse;
  const editeur = el("div", { class: "editeur" },
    el("p", {}, "Écris la réponse que Cain aurait dû donner. Elle remplace la sienne dans la conversation."),
    zone,
    el("div", { class: "ligne-action" },
      el("button", { class: "bouton", type: "button", onclick: () => editeur.remove() }, "Annuler"),
      el("button", { class: "bouton principal", type: "button", onclick: async () => {
        const texte = zone.value.trim();
        if (!texte) return toast("La réponse est vide.", true);
        try {
          await ajouterCorrection(e.question, texte);
          e.reponse = texte;
          e.statut = "corrigee";
          sauver();
          dessinerEchange(e);
        } catch (err) { toast((err as Error).message, true); }
      } }, "Retenir cette réponse"),
    ),
  );
  corps.append(editeur);
  zone.focus();
  zone.select();
}

function basculerPropositions(e: Echange, corps: HTMLElement): void {
  const existant = corps.querySelector(".propositions");
  if (existant) { existant.remove(); return; }
  const liste = el("div", { class: "propositions" });
  e.candidats.forEach((c, i) => {
    const choisie = i === e.choisi && e.statut !== "corrigee";
    liste.append(el("div", { class: "proposition" + (choisie ? " choisie" : "") },
      el("div", { class: "proposition-tete" },
        el("span", {}, `Proposition ${i + 1} · score ${c.score.toFixed(2).replace(".", ",")}${i === 0 ? " · choisie par Cain" : ""}`),
        choisie ? el("span", {}, "affichée")
          : el("button", { class: "action", onclick: () => {
              e.choisi = i; e.reponse = c.texte; e.statut = "neutre";
              sauver(); dessinerEchange(e);
            } }, "Choisir celle-ci"),
      ),
      el("p", {}, c.texte),
    ));
  });
  corps.querySelector(".actions")!.after(liste);
}

async function demander(e: Echange): Promise<void> {
  e.reponse = ""; e.erreur = undefined; e.candidats = []; e.statut = "neutre";
  dessinerEchange(e);
  fil.scrollTop = fil.scrollHeight;
  occupe(true);
  try {
    if (e.calcul) {
      const r = await appel<{ ok: boolean; resultat: string }>("/api/calcul", "POST", { expression: e.question.replace(/^\/calcul\s*/, "") });
      e.reponse = r.resultat;
    } else {
      const r = await appel<{ candidats: Candidat[]; retires: number }>("/api/repondre", "POST", {
        historique: historiqueAvant(e), question: e.question,
        temperature: Number($<HTMLInputElement>("temperature").value), candidats: Number($<HTMLSelectElement>("candidats").value),
      });
      if (!r.candidats.length) throw new Error("Cain n'a pas réussi à produire une réponse exploitable. Essaie de reformuler.");
      e.candidats = r.candidats; e.choisi = 0; e.reponse = r.candidats[0].texte; e.retires = r.retires;
    }
  } catch (err) {
    e.erreur = (err as Error).message;
  } finally {
    occupe(false);
    sauver();
    dessinerEchange(e);
    fil.scrollTop = fil.scrollHeight;
  }
}

let attenteReponse = false;
function occupe(oui: boolean): void {
  attenteReponse = oui;
  $<HTMLButtonElement>("bouton-envoyer").disabled = oui;
}

async function envoyer(texte: string): Promise<void> {
  texte = texte.trim();
  if (!texte || attenteReponse || !courante) return;
  if (!conversations.includes(courante)) conversations.push(courante);
  if (!courante.echanges.length) {
    courante.titre = texte.length > 48 ? texte.slice(0, 46) + "…" : texte;
    $("titre-conversation").textContent = courante.titre;
    accueil.remove();
  }
  courante.date = Date.now();
  const e: Echange = { id: id(), question: texte, candidats: [], choisi: 0, reponse: "", statut: "neutre", calcul: /^\/calcul\s/.test(texte) };
  courante.echanges.push(e);
  // L'ancien dernier échange perd son bouton « Régénérer ».
  const precedent = courante.echanges.at(-2);
  if (precedent) dessinerEchange(precedent);
  afficherEchange(e, true);
  afficherListe();
  await demander(e);
}

const zoneMessage = $<HTMLTextAreaElement>("message");
const ajusterHauteur = () => { zoneMessage.style.height = "auto"; zoneMessage.style.height = zoneMessage.scrollHeight + "px"; };
zoneMessage.addEventListener("input", ajusterHauteur);
zoneMessage.addEventListener("keydown", (ev) => {
  if (ev.key === "Enter" && !ev.shiftKey && !ev.isComposing) { ev.preventDefault(); $<HTMLFormElement>("saisie").requestSubmit(); }
});
$("saisie").addEventListener("submit", (ev) => {
  ev.preventDefault();
  if (attenteReponse) return;
  const texte = zoneMessage.value;
  zoneMessage.value = "";
  ajusterHauteur();
  envoyer(texte);
});
for (const b of document.querySelectorAll<HTMLButtonElement>(".suggestion")) b.addEventListener("click", () => envoyer(b.textContent ?? ""));
$("nouvelle").addEventListener("click", () => { allerA("discussion"); nouvelleConversation(); });

const curseur = $<HTMLInputElement>("temperature");
const majTemperature = () => ($("valeur-temperature").textContent = Number(curseur.value).toFixed(2).replace(".", ","));
curseur.addEventListener("input", () => { majTemperature(); localStorage.setItem("cain.temperature", curseur.value); });
$<HTMLSelectElement>("candidats").addEventListener("change", (ev) => localStorage.setItem("cain.candidats", (ev.target as HTMLSelectElement).value));
curseur.value = localStorage.getItem("cain.temperature") ?? "0.6";
$<HTMLSelectElement>("candidats").value = localStorage.getItem("cain.candidats") ?? "3";
majTemperature();

// ---------- Navigation ----------
function allerA(vue: string): void {
  for (const b of document.querySelectorAll<HTMLElement>(".onglet[data-vue]")) b.classList.toggle("actif", b.dataset.vue === vue);
  for (const s of document.querySelectorAll<HTMLElement>(".vue")) s.classList.toggle("active", s.id === `vue-${vue}`);
  $("zone-conversations").classList.toggle("cache", vue !== "discussion");
  if (vue === "corrections") chargerCorrections();
  if (vue === "web") chargerSources();
  if (vue === "discussion") zoneMessage.focus();
  history.replaceState(null, "", `#${vue}`);
}
for (const b of document.querySelectorAll<HTMLElement>(".onglet[data-vue]")) b.addEventListener("click", () => allerA(b.dataset.vue!));

// ---------- Corrections ----------
let corrections: { q: string; r: string }[] = [];
async function chargerCorrections(): Promise<void> {
  try { corrections = await appel("/api/corrections"); afficherCorrections(); }
  catch (err) { toast((err as Error).message, true); }
}
function afficherCorrections(): void {
  const filtre = $<HTMLInputElement>("filtre").value.trim().toLowerCase();
  const liste = filtre ? corrections.filter((c) => (c.q + " " + c.r).toLowerCase().includes(filtre)) : corrections;
  const ul = $("liste-corrections");
  ul.replaceChildren();
  $("compte-corrections").textContent = filtre ? `${liste.length} sur ${corrections.length}` : `${corrections.length} correction${corrections.length > 1 ? "s" : ""}`;
  for (const c of liste) {
    ul.append(el("li", {},
      el("div", { class: "q" }, c.q),
      el("div", { class: "r" }, c.r),
      el("button", { class: "bouton danger", onclick: async () => {
        if (!confirm("Retirer cette correction ? Cain ne l'apprendra plus.")) return;
        try { await appel("/api/corrections", "DELETE", { question: c.q, reponse: c.r }); await chargerCorrections(); rafraichirEtat(); }
        catch (err) { toast((err as Error).message, true); }
      } }, "Retirer"),
    ));
  }
  if (!liste.length) ul.append(el("li", { class: "vide" }, corrections.length ? "Aucun résultat." : "Aucune correction pour l'instant : valide ou corrige des réponses dans la discussion."));
}
$("filtre").addEventListener("input", afficherCorrections);
$("ajout-correction").addEventListener("submit", async (ev) => {
  ev.preventDefault();
  const q = $<HTMLInputElement>("ajout-question"), r = $<HTMLTextAreaElement>("ajout-reponse");
  try {
    await ajouterCorrection(q.value, r.value);
    q.value = ""; r.value = "";
    await chargerCorrections();
  } catch (err) { toast((err as Error).message, true); }
});
$("bouton-envoyer-github").addEventListener("click", async () => {
  try {
    const { code } = await lancerTache("/api/envoyer", {}, $("journal-envoi"));
    toast(code ? "Envoi raté : regarde le journal." : "Corrections envoyées sur GitHub.", !!code);
    chargerCorrections();
  } catch (err) { toast((err as Error).message, true); }
});

// ---------- Apprendre ----------
$("bouton-apprendre").addEventListener("click", async () => {
  const resultat = $("resultat-apprendre");
  resultat.className = "resultat cache";
  try {
    const { code, texte } = await lancerTache("/api/apprendre", { etapes: Number($<HTMLInputElement>("etapes-corrections").value) }, $("journal-apprendre"));
    const mesure = texte.match(/Erreur sur tes corrections : ([\d.]+) -> ([\d.]+)/);
    const detail = mesure ? ` Erreur sur tes corrections : ${mesure[1].replace(".", ",")} → ${mesure[2].replace(".", ",")}.` : "";
    if (!code && texte.includes("RETENU")) {
      resultat.className = "resultat ok";
      resultat.textContent = `Retenu : Cain utilise maintenant son cerveau corrigé.${detail}`;
    } else {
      resultat.className = "resultat non";
      resultat.textContent = code ? "Apprentissage impossible : regarde le journal ci-dessous."
        : `Écarté : les mesures ne se sont pas améliorées, l'ancien cerveau est gardé.${detail} Essaie avec plus d'étapes, ou laisse faire la nuit.`;
    }
  } catch (err) { toast((err as Error).message, true); }
});
$("bouton-arreter").addEventListener("click", () => appel("/api/arreter", "POST", {}).catch(() => undefined));

// ---------- Web ----------
async function chargerSources(): Promise<void> {
  try {
    const sources = await appel<{ url: string; date: string; caracteres: number }[]>("/api/sources");
    const ul = $("liste-sources");
    ul.replaceChildren();
    for (const s of sources) {
      const date = new Date(s.date).toLocaleDateString("fr-FR", { day: "numeric", month: "short", year: "numeric" });
      const lien = el("a", { href: s.url, target: "_blank", rel: "noopener noreferrer", title: s.url }, s.url.replace(/^https?:\/\//, ""));
      ul.append(el("li", {}, lien, el("span", {}, `${date} · ${(s.caracteres / 1000).toFixed(1).replace(".", ",")} k caractères`)));
    }
    if (!sources.length) ul.append(el("li", { class: "vide" }, "Aucune page enregistrée pour l'instant."));
  } catch (err) { toast((err as Error).message, true); }
}
async function tacheWeb(url: string, corps: unknown, succes: string): Promise<void> {
  try {
    const { code } = await lancerTache(url, corps, $("journal-web"));
    toast(code ? "Terminé avec une erreur : regarde le journal." : succes, !!code);
    chargerSources();
  } catch (err) { toast((err as Error).message, true); }
}
$("form-chercher").addEventListener("submit", (ev) => {
  ev.preventDefault();
  tacheWeb("/api/web/chercher", { sujet: $<HTMLInputElement>("sujet").value, pages: Number($<HTMLInputElement>("pages").value) }, "Pages lues et enregistrées.");
});
$("form-lire").addEventListener("submit", (ev) => {
  ev.preventDefault();
  tacheWeb("/api/web/lire", { url: $<HTMLInputElement>("url").value }, "Page lue et enregistrée.");
});
$("bouton-apprendre-web").addEventListener("click", () =>
  tacheWeb("/api/web/apprendre", { etapes: Number($<HTMLInputElement>("etapes-web").value) }, "Apprentissage web terminé."));

// ---------- État ----------
async function rafraichirEtat(): Promise<void> {
  const point = $("point-etat");
  try {
    const e = await appel<Etat>("/api/etat");
    $("nb-corrections").textContent = String(e.corrections);
    $("nb-sources").textContent = String(e.sources);
    if (e.cerveau) {
      const nom = e.cerveau.chemin.replace(/^cerveau\//, "");
      $("cerveau-titre").textContent = e.tache ? `Occupé : ${e.tache}` : "Cain est prêt";
      $("cerveau-detail").textContent = EN_LIGNE ? `En ligne · cerveau de parole à l'étape ${e.cerveau.etape.toLocaleString("fr-FR")}` :
        `${nom} · étape ${e.cerveau.etape.toLocaleString("fr-FR")} · ${(e.cerveau.parametres / 1e6).toFixed(1).replace(".", ",")} M de paramètres`;
      point.className = "point " + (e.tache ? "occupe" : "ok");
    } else {
      $("cerveau-titre").textContent = "Cerveau indisponible";
      $("cerveau-detail").textContent = e.erreur;
      point.className = "point ko";
    }
    $("etat-envoi").textContent = EN_LIGNE ? `${e.corrections} correction(s), enregistrées dans le bot : l'entraînement de nuit les reprend tout seul.` :
      e.nonEnvoyees < 0 ? `${e.corrections} correction(s) sur ton PC. Impossible de comparer avec GitHub (fais un git fetch).`
      : e.nonEnvoyees === 0 ? `Tout est à jour : ${e.corrections} correction(s), toutes déjà sur GitHub.`
      : `${e.nonEnvoyees} correction(s) sur ${e.corrections} pas encore envoyée(s) sur GitHub.`;
  } catch (err) {
    $("cerveau-titre").textContent = EN_LIGNE ? "Cain injoignable" : "Serveur injoignable";
    $("cerveau-detail").textContent = EN_LIGNE ? (err as Error).message : "Relance ./cain interface";
    point.className = "point ko";
  }
}

// ---------- Démarrage ----------
if (EN_LIGNE) {                                            // en ligne : pas d'apprentissage ni de web (ils tournent sur ton PC ou la nuit)
  for (const v of ["apprendre", "web"]) document.querySelector<HTMLElement>(`.onglet[data-vue="${v}"]`)?.classList.add("cache");
  $("bouton-envoyer-github").classList.add("cache");
  const sous = document.querySelector<HTMLElement>(".marque small"); if (sous) sous.textContent = "en ligne, son propre réseau";
  document.querySelector<HTMLElement>(".reglages")?.classList.add("cache");      // le bot choisit lui-même sa réponse
  for (const e of document.querySelectorAll<HTMLElement>(".hors-ligne")) e.classList.add("cache");
  for (const e of document.querySelectorAll<HTMLElement>("button, p, small, div")) {   // le calcul vérifié est sur ton PC ou dans le bot
    if (!e.children.length && /^\/calcul/.test(e.textContent?.trim() ?? "")) e.classList.add("cache");
  }
}
nouvelleConversation();
const derniere = [...conversations].sort((a, b) => b.date - a.date)[0];
if (derniere) ouvrir(derniere);
allerA((EN_LIGNE ? ["discussion", "corrections"] : ["discussion", "corrections", "apprendre", "web"]).includes(location.hash.slice(1)) ? location.hash.slice(1) : "discussion");
rafraichirEtat();
setInterval(rafraichirEtat, 15000);
