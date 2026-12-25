// The list on the left, the search, and large pictures. No network is needed.
(function () {
  const pages = window.pages || [], here = document.body.dataset.page;
  const list = document.getElementById("list"), search = document.getElementById("search");
  const make = (name, text, parent) => {
    const e = document.createElement(name);
    if (text) e.textContent = text;
    if (parent) parent.appendChild(e);
    return e;
  };
  const row = (page, parent, note) => {
    const a = make("a", page[1], parent);
    a.href = page[0] + ".html";
    if (page[0] === here) a.className = "here";
    if (note) make("small", note, a);
    return a;
  };
  const groups = [];
  for (const p of pages) if (!groups.includes(p[2])) groups.push(p[2]);
  const show_all = () => {
    list.replaceChildren();
    const now = pages.find(p => p[0] === here);
    let part = "";
    for (const g of groups) {
      const first = pages.find(p => p[2] === g)[0], of = first.startsWith("node-") ? "Nodes" : g === "Reference" ? "Lists" : "Features";
      if (of !== part) make("h4", part = of, list);
      const d = make("details", "", list);
      make("summary", g, d);
      d.open = now ? now[2] === g : false;
      for (const p of pages) if (p[2] === g) row(p, d);
    }
    const mine = list.querySelector(".here");
    if (mine) mine.scrollIntoView({ block: "center" });
  };
  // Every word must be there. Titles count most, then the name in the script.
  const find = text => {
    const words = text.toLowerCase().split(/\s+/).filter(Boolean), found = [];
    for (const p of pages) {
      const title = p[1].toLowerCase(), name = p[3].toLowerCase(), about = p[4].toLowerCase(), all = p[5].toLowerCase();
      let points = 0;
      for (const w of words) {
        const at = title.indexOf(w);
        const one = name === w ? 60 : at === 0 ? 50 : at > 0 ? 35 : name.includes(w) ? 30 : about.includes(w) ? 15 : all.includes(w) ? 3 : 0;
        if (!one) { points = 0; break; }
        points += one;
      }
      if (points) found.push([points, p]);
    }
    return found.sort((a, b) => b[0] - a[0]).slice(0, 60).map(f => f[1]);
  };
  const look = () => {
    const text = search.value.trim();
    try { sessionStorage.setItem("search", text); } catch (e) { /* not every browser lets a file keep something */ }
    if (!text) return show_all();
    list.replaceChildren();
    const found = find(text);
    if (!found.length) make("p", "Nothing has all of these words. Try fewer.", list);
    for (const p of found) row(p, list, p[2] + (p[3] ? ", " + p[3] : ""));
  };
  search.addEventListener("input", look);
  search.addEventListener("keydown", e => {
    const first = list.querySelector("a");
    if (e.key === "Enter" && search.value && first) location.href = first.href;
    if (e.key === "Escape") search.value = "", look();
  });
  document.addEventListener("keydown", e => {
    const zoom = document.getElementById("zoom");
    if (e.key === "Escape" && zoom) zoom.remove();
    if (e.key === "/" && document.activeElement !== search) search.focus(), e.preventDefault();
  });
  document.addEventListener("click", e => {
    const zoom = document.getElementById("zoom");
    if (zoom) return zoom.remove();
    const link = e.target.closest("figure a");
    if (!link || e.ctrlKey || e.shiftKey || e.metaKey) return;
    e.preventDefault();
    const box = make("div", "", document.body), img = make("img", "", box);
    box.id = "zoom";
    img.src = link.href;
    img.alt = link.querySelector("img").alt;
  });
  show_all();
})();
