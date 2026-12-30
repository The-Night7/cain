// Page de stats de l'entraînement de Cain (interface.myriota.fr/stats).
// Toutes les mesures des journaux d'entraînement : /api/stats, redirigé vers le bot (cain/stats_*.jsonl), voir vercel.json.
export {};

interface Point {
  t: string; etape?: number; src?: string;
  erreur?: number; jamais?: number;                                     // parole
  perte?: number; car?: number; car_exp?: number; parfaites?: number; lignes?: number;   // lecture
}
let DONNEES: { parole: Point[]; lecture: Point[] } = { parole: [], lecture: [] };

interface Serie { nom: string; couleur: string; cle: keyof Point; format: (v: number) => string }
interface Options { titre: string; aide: string; series: Serie[]; min?: number; max?: number }

const NS = "http://www.w3.org/2000/svg";
const LARG = 640, HAUT = 260, M = { g: 52, d: 16, h: 12, b: 30 };

function el<K extends keyof HTMLElementTagNameMap>(tag: K, attrs: Record<string, string> = {}, texte = ""): HTMLElementTagNameMap[K] {
  const e = document.createElement(tag);
  for (const [k, v] of Object.entries(attrs)) e.setAttribute(k, v);
  if (texte) e.textContent = texte;
  return e;
}
function svgEl(tag: string, attrs: Record<string, string | number>): SVGElement {
  const e = document.createElementNS(NS, tag) as SVGElement;
  for (const [k, v] of Object.entries(attrs)) e.setAttribute(k, String(v));
  return e;
}
const temps = (p: Point) => Date.parse(p.t);
const fr = new Intl.NumberFormat("fr-FR");
const dateCourte = (ms: number) => new Date(ms).toLocaleString("fr-FR", { timeZone: "Africa/Casablanca", day: "2-digit", month: "2-digit", hour: "2-digit", minute: "2-digit" }).replace(" ", " · ");
const jour = (ms: number) => new Date(ms).toLocaleDateString("fr-FR", { timeZone: "Africa/Casablanca", day: "2-digit", month: "2-digit" });
const heure = (ms: number) => new Date(ms).toLocaleTimeString("fr-FR", { timeZone: "Africa/Casablanca", hour: "2-digit", minute: "2-digit" });

function graduations(min: number, max: number, n = 4): number[] {
  const pas0 = (max - min) / n || 1, p10 = Math.pow(10, Math.floor(Math.log10(pas0)));
  const pas = [1, 2, 2.5, 5, 10].map(k => k * p10).find(k => k >= pas0) ?? pas0;
  const out: number[] = [];
  for (let v = Math.ceil(min / pas) * pas; v <= max + 1e-9; v += pas) out.push(+v.toFixed(6));
  return out;
}
function couleur(nom: string): string { return getComputedStyle(document.documentElement).getPropertyValue(nom).trim(); }

function graphe(parent: HTMLElement, points: Point[], o: Options): void {
  const carte = el("div", { class: "graphe" });
  carte.append(el("h3", {}, o.titre), el("p", { class: "aide" }, o.aide));
  parent.append(carte);
  const ser = o.series.map(s => ({ ...s, pts: points.filter(p => typeof p[s.cle] === "number").map(p => ({ x: temps(p), y: p[s.cle] as number, p })) }));
  const tous = ser.flatMap(s => s.pts);
  if (!tous.length) { carte.append(el("div", { class: "vide" }, "Pas encore de mesure : elles arrivent dans l'heure qui suit le début de l'entraînement.")); return; }
  if (ser.length > 1) {
    const lg = el("div", { class: "legende" });
    for (const s of ser) { const sp = el("span", {}, s.nom); sp.style.setProperty("--c", couleur(s.couleur)); lg.append(sp); }
    carte.append(lg);
  }
  let x0 = Math.min(...tous.map(p => p.x)), x1 = Math.max(...tous.map(p => p.x));
  if (x1 - x0 < 3600e3) { x0 -= 1800e3; x1 += 1800e3; }
  let y0 = o.min ?? Math.min(...tous.map(p => p.y)), y1 = o.max ?? Math.max(...tous.map(p => p.y));
  if (o.min === undefined) y0 -= (y1 - y0) * 0.08 || Math.abs(y0) * 0.05 || 1;
  if (o.max === undefined) y1 += (y1 - y0) * 0.08 || Math.abs(y1) * 0.05 || 1;
  const X = (v: number) => M.g + (v - x0) / (x1 - x0) * (LARG - M.g - M.d);
  const Y = (v: number) => HAUT - M.b - (v - y0) / (y1 - y0) * (HAUT - M.h - M.b);
  const svg = svgEl("svg", { viewBox: `0 0 ${LARG} ${HAUT}`, role: "img", "aria-label": o.titre }) as SVGSVGElement;
  const fmt = ser[0].format;
  for (const v of graduations(y0, y1)) {                                  // grille et axe des valeurs, discrets
    svg.append(svgEl("line", { x1: M.g, x2: LARG - M.d, y1: Y(v), y2: Y(v), stroke: couleur("--grille"), "stroke-width": 1 }));
    const t = svgEl("text", { x: M.g - 8, y: Y(v) + 4, "text-anchor": "end" }); t.textContent = fmt(v); svg.append(t);
  }
  const nbJours = (x1 - x0) / 864e5;
  const tx = graduations(x0, x1, Math.min(6, Math.max(2, Math.round(nbJours * 2))));
  for (const v of tx.length >= 2 ? tx : [x0, x1]) {
    const t = svgEl("text", { x: X(v), y: HAUT - 8, "text-anchor": "middle" }); t.textContent = nbJours > 1.5 ? jour(v) : heure(v); svg.append(t);
  }
  for (const s of ser) {                                                  // traits 2 px, points ≥ 8 px cerclés du fond
    const c = couleur(s.couleur);
    if (s.pts.length > 1) svg.append(svgEl("polyline", { points: s.pts.map(p => `${X(p.x)},${Y(p.y)}`).join(" "), fill: "none", stroke: c, "stroke-width": 2, "stroke-linejoin": "round", "stroke-linecap": "round" }));
    const der = s.pts[s.pts.length - 1];
    for (const p of s.pts) if (s.pts.length <= 60 || p === der) svg.append(svgEl("circle", { cx: X(p.x), cy: Y(p.y), r: p === der ? 5 : 3, fill: c, stroke: couleur("--carte"), "stroke-width": 2 }));
    const t = svgEl("text", { x: Math.min(X(der.x), LARG - M.d) - 6, y: Y(der.y) - 10, "text-anchor": "end" });   // dernière valeur, seule étiquette
    t.textContent = s.format(der.y); t.setAttribute("style", `fill:${couleur("--texte")};font-weight:600`); svg.append(t);
  }
  const croix = svgEl("line", { y1: M.h, y2: HAUT - M.b, stroke: couleur("--doux"), "stroke-width": 1, "stroke-dasharray": "3 3", visibility: "hidden" });
  svg.append(croix);
  const zone = svgEl("rect", { x: M.g, y: 0, width: LARG - M.g - M.d, height: HAUT, fill: "transparent" });
  svg.append(zone); carte.append(svg);
  const bulle = el("div", { class: "bulle" }); carte.append(bulle);
  const xs = [...new Set(tous.map(p => p.x))].sort((a, b) => a - b);
  const montrer = (ev: PointerEvent) => {
    const r = svg.getBoundingClientRect(), vx = (ev.clientX - r.left) / r.width * LARG;
    const x = xs.reduce((m, v) => Math.abs(X(v) - vx) < Math.abs(X(m) - vx) ? v : m, xs[0]);
    croix.setAttribute("x1", String(X(x))); croix.setAttribute("x2", String(X(x))); croix.setAttribute("visibility", "visible");
    bulle.replaceChildren(el("div", {}, dateCourte(x)));
    for (const s of ser) {
      const p = s.pts.find(q => q.x === x); if (!p) continue;
      const l = el("div"); l.append(document.createTextNode(`${s.nom} : `), el("b", {}, s.format(p.y))); bulle.append(l);
    }
    const etape = tous.find(q => q.x === x)?.p.etape;
    if (etape !== undefined) bulle.append(el("div", {}, `étape ${fr.format(etape)}`));
    bulle.style.display = "block";
    const cr = carte.getBoundingClientRect(), px = ev.clientX - cr.left;
    bulle.style.left = `${Math.min(Math.max(px + 14, 8), cr.width - bulle.offsetWidth - 8)}px`;
    bulle.style.top = `${ev.clientY - cr.top - bulle.offsetHeight - 14}px`;
  };
  zone.addEventListener("pointermove", montrer as EventListener);
  zone.addEventListener("pointerdown", montrer as EventListener);
  zone.addEventListener("pointerleave", () => { bulle.style.display = "none"; croix.setAttribute("visibility", "hidden"); });
}

function dernier(pts: Point[], cle: keyof Point): Point | undefined {
  for (let i = pts.length - 1; i >= 0; i--) if (typeof pts[i][cle] === "number") return pts[i];
  return undefined;
}
function tuile(parent: HTMLElement, lib: string, val: string, sous: string, actif?: boolean): void {
  const t = el("div", { class: "tuile" });
  t.append(el("div", { class: "lib" }, lib), el("div", { class: "val" }, val));
  const s = el("div", { class: "sous" }, sous);
  if (actif !== undefined) {
    const e = el("span", { class: "etat" + (actif ? " on" : "") }); e.append(el("i"), document.createTextNode(actif ? "en cours" : "à l'arrêt"));
    s.append(document.createTextNode(" · "), e);
  }
  t.append(s); parent.append(t);
}

function tableau(parent: HTMLElement): void {
  const lignes = [
    ...DONNEES.lecture.map(p => ({ g: "Lecture", p })), ...DONNEES.parole.map(p => ({ g: "Parole", p })),
  ].sort((a, b) => temps(b.p) - temps(a.p));
  const t = el("table"), h = el("tr");
  for (const c of ["Quand", "Quoi", "Étape", "Caractères justes", "Lignes parfaites", "Erreur (pages jamais lues)", "Erreur / perte d'entraînement"]) h.append(el("th", {}, c));
  t.append(h);
  for (const { g, p } of lignes) {
    const r = el("tr");
    const cel = [dateCourte(temps(p)), g, p.etape !== undefined ? fr.format(p.etape) : "",
      p.car !== undefined ? `${p.car} %` + (p.car_exp !== undefined ? ` (${p.car_exp} % avec exposants)` : "") : "",
      p.parfaites !== undefined ? `${p.parfaites} / ${p.lignes ?? "?"}` : "", p.jamais !== undefined ? String(p.jamais) : "",
      p.erreur !== undefined ? String(p.erreur) : p.perte !== undefined ? String(p.perte) : ""];
    for (const c of cel) r.append(el("td", {}, c));
    t.append(r);
  }
  parent.append(t);
}

function lancer(): void {
  const L = [...DONNEES.lecture].sort((a, b) => temps(a) - temps(b)), P = [...DONNEES.parole].sort((a, b) => temps(a) - temps(b));
  const maintenant = Date.now(), actif = (pts: Point[]) => pts.length > 0 && maintenant - temps(pts[pts.length - 1]) < 2.5 * 3600e3;
  document.getElementById("maj")!.textContent = `Dernière mesure : ${dateCourte(Math.max(...[...L, ...P].map(temps)))} (heure du Maroc)`;
  const pc = (v: number) => `${fr.format(+v.toFixed(1))} %`, n = (v: number) => fr.format(Math.round(v)), d3 = (v: number) => fr.format(+v.toFixed(3));
  for (const id of ["tuiles", "g-lecture", "g-parole", "tableau"]) document.getElementById(id)!.replaceChildren();   // redessin complet
  const T = document.getElementById("tuiles")!;
  const c = dernier(L, "car"), j = dernier(P, "jamais"), le = dernier(L, "etape"), pe = dernier(P, "etape");
  tuile(T, "Lecture · caractères justes sur ton écriture", c ? pc(c.car!) : "—", c ? `${c.parfaites} lignes parfaites sur ${c.lignes}` : "mesuré toutes les 15 min d'entraînement");
  tuile(T, "Lecture · étape", le ? fr.format(le.etape!) : "—", le ? dateCourte(temps(le)) : "", actif(L));
  tuile(T, "Parole · erreur sur des pages jamais lues", j ? fr.format(j.jamais!) : "—", "plus c'est bas, mieux il parle");
  tuile(T, "Parole · étape", pe ? fr.format(pe.etape!) : "—", pe ? dateCourte(temps(pe)) : "", actif(P));
  const GL = document.getElementById("g-lecture")!, GP = document.getElementById("g-parole")!;
  graphe(GL, L, { titre: "Caractères justes sur ton écriture", aide: "Sur 30 de tes lignes manuscrites de contrôle, jamais apprises. Plus haut = mieux.",
    series: [{ nom: "caractères", couleur: "--serie-1", cle: "car", format: pc }, { nom: "avec exposants et indices", couleur: "--serie-2", cle: "car_exp", format: pc }] });
  graphe(GL, L, { titre: "Perte d'entraînement (lecture)", aide: "Sur les lignes qu'il apprend, moyenne par tranche de 5 minutes. Plus bas = mieux.",
    series: [{ nom: "perte", couleur: "--serie-1", cle: "perte", format: d3 }] });
  graphe(GL, L, { titre: "Étapes d'apprentissage (lecture)", aide: "Chaque étape = un lot de lignes lues et corrigées.", min: 0,
    series: [{ nom: "étape", couleur: "--serie-1", cle: "etape", format: n }] });
  graphe(GP, P, { titre: "Erreur sur des pages jamais lues", aide: "Mesurée toutes les 15 min sur des textes qu'il n'a jamais vus. Plus bas = mieux.",
    series: [{ nom: "erreur", couleur: "--serie-1", cle: "jamais", format: d3 }] });
  graphe(GP, P, { titre: "Erreur d'entraînement (parole)", aide: "Sur les textes qu'il apprend, moyenne par tranche de 5 minutes. Plus bas = mieux.",
    series: [{ nom: "erreur", couleur: "--serie-1", cle: "erreur", format: d3 }] });
  graphe(GP, P, { titre: "Étapes d'apprentissage (parole)", aide: "Chaque étape = un lot de textes lus.", min: 0,
    series: [{ nom: "étape", couleur: "--serie-1", cle: "etape", format: n }] });
  tableau(document.getElementById("tableau")!);
}
// Page vivante : relit les mesures chaque minute (et dès que tu reviens sur l'onglet), sans recharger la page.
let signature = "";
async function actualiser(): Promise<void> {
  try {
    const r = await fetch("/api/stats", { cache: "no-store" });
    const d = await r.json() as typeof DONNEES, sig = JSON.stringify(d);
    if (sig !== signature) { signature = sig; DONNEES = d; lancer(); }
  } catch {
    if (!signature) document.getElementById("maj")!.textContent = "Stats injoignables pour l'instant : nouvel essai dans une minute.";
  }
}
actualiser();
setInterval(actualiser, 60_000);
document.addEventListener("visibilitychange", () => { if (!document.hidden) actualiser(); });
