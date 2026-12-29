let activeLocale = "en";
let words = catalogs.en;
const statusKeys = ["all","partial","untested","failed","hardware","javascript","passed","blocked"];

function statusName(status) {
    const index = tones.findIndex(entry => entry[0] === status);
    return words[statusKeys[index]] || status;
}

function resolveLanguage(requested) {
    for (const tag of requested) {
        try {
            const locale = new Intl.Locale(tag);
            if (locale.language==="zh")
                return locale.maximize().script === "Hant" ? "zh-TW" : "zh-CN";
            if (locale.language==="pt")
                return "pt-BR";
            if (Object.hasOwn(catalogs,locale.language))
                return locale.language;
        } catch {
            continue;
        }
    }
    return "en";
}

function applyLanguage(choice) {
    activeLocale = resolveLanguage(choice ? [choice] : navigator.languages);
    words = catalogs[activeLocale];
    document.documentElement.lang = activeLocale;
    document.documentElement.dir = activeLocale==="ar" ? "rtl" : "ltr";
    document.title = "PipeLang · "+words.heading;
    document.querySelector("h1").textContent = words.heading;
    const language = byId("language");
    language.options[0].text = words.system;
    language.setAttribute("aria-label",words.language);
    byId("refresh").textContent = words.refresh;
    byId("load").textContent = words.load;
    byId("clear").textContent = words.reset;
    byId("close").textContent = words.close+" ×";
    byId("close").setAttribute("aria-label",words.close);
    byId("query").placeholder = words.search+"…";
    byId("query").setAttribute("aria-label",words.search);
    byId("profile").setAttribute("aria-label",words.profile);
    byId("owner").setAttribute("aria-label",words.owner);
    byId("metrics").setAttribute("aria-label",words.status);
}

function setupLanguages() {
    const selector = byId("language");
    selector.add(new Option("System",""));
    for (const [code,labels] of Object.entries(catalogs))
        selector.add(new Option(labels.name,code));
    try {
        const saved = localStorage.getItem("pl-port-language");
        if (Object.hasOwn(catalogs,saved))
            selector.value = saved;
    } catch {
        // Local files may run with browser storage disabled.
    }
    applyLanguage(selector.value);
    selector.onchange = () => {
        const fields = ["query","owner","profile"];
        const values = fields.map(id => byId(id).value);
        const previousView = view;
        const previousStatus = selected;
        applyLanguage(selector.value);
        drawSnapshot(data,sourceName);
        fields.forEach((id,index) => byId(id).value = values[index]);
        view = previousView;
        selected = previousStatus;
        render();
        try {
            localStorage.setItem("pl-port-language",selector.value);
        } catch {
            // Selection still applies to the current page.
        }
    };
    window.addEventListener("languagechange",() => {
        if (!selector.value)
            selector.onchange();
    });
}
