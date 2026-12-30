"use strict";
const byId = id => document.getElementById(id);
function unpack(id) {
    const bytes = Uint8Array.from(atob(byId(id).textContent.trim()), c => c.charCodeAt(0));
    return JSON.parse(new TextDecoder().decode(bytes));
}
const metadata = unpack("metadata");
const embedded = unpack("snapshot");
const tones = [
    ["all", "All operations"],
    ["partial", "Partial"],
    ["untested on this candidate", "Untested"],
    ["failed in simulation", "Simulation failed"],
    ["physical evidence required", "Hardware needed"],
    ["test host requires JavaScript", "JS host needed"],
    ["passed", "Passed"],
    ["blocked", "Blocked"]
];
const core = new Set(embedded.operations.filter(item => item.target === "linux-x64").slice(0,13).map(item => item.operation));
const targetIds = new Set(embedded.targets.map(item => item.target.id));
const identity = item => JSON.stringify([item.target, item.operation]);
const contracts = new Set(embedded.operations.map(identity));
const names = ["targets", "operations", "stories"];
const format = number => number.toLocaleString(activeLocale);
const desktop = item => item.operation.startsWith("desktop-story-");
const issue = item => item.operation.slice(14);
const title = item => desktop(item)
    ? "#" + issue(item) + " · " + (metadata.stories[item.operation] || "Desktop story")
    : item.operation.replaceAll("-", " ");
const tone = item => tones.findIndex(entry => entry[0] === item.status);
let data = embedded;
let selected = 0;
let view = 0;
let rows;
let linked = true;
let sourceName;
function add(parent, tag, text, className) {
    const element = document.createElement(tag);
    if (text !== undefined)
        element.textContent = text;
    if (className)
        element.className = className;
    parent.append(element);
    return element;
}
function button(parent, text, action, className) {
    const element = add(parent,"button",text,className);
    element.onclick = action;
    return element;
}
function setOptions(id, text, values) {
    const select = byId(id);
    select.replaceChildren(new Option(text,""));
    for (const value of [...new Set(values)].sort((a,b) => a.localeCompare(b,"en",{numeric:true})))
        select.add(new Option(value,value));
}
function drawSnapshot(matrix, source) {
    const records = matrix.operations;
    if (!Array.isArray(records) || !Array.isArray(matrix.targets) ||
        matrix.targets.length !== targetIds.size || records.length !== contracts.size ||
        new Set(matrix.targets.map(row => row.target.id)).size !== targetIds.size ||
        new Set(records.map(identity)).size !== contracts.size ||
        !matrix.targets.every(row => targetIds.has(row.target.id) && typeof row.target.profile === "string" && typeof row.target.owner === "string") ||
        !records.every(item => contracts.has(identity(item)) && tone(item)>0 &&
            typeof item.open === "boolean" && Array.isArray(item.candidate) && Array.isArray(item.earlier)) ||
        typeof matrix.promotion !== "boolean" || typeof matrix.sourceRevision !== "string")
        throw Error("Expected a complete PL-PORT matrix with the same targets, operations and supported statuses.");
    sourceName = source;
    data = matrix;
    linked = matrix === embedded;
    rows = matrix.targets.map(entry => ({
        ...entry, items:records.filter(item => item.target === entry.target.id)
    }));
    const open = records.filter(item => item.open).length;
    byId("promotion").textContent = matrix.promotion ? words.promoted : words.hold;
    byId("subtitle").textContent = [
        words.targets+" "+format(rows.length),
        words.openOperations+" "+format(open),
        words.desktopCells+" "+format(records.filter(desktop).length),
        linked ? words.checks+" "+format(metadata.checks) : words.external
    ].join("  ·  ");
    byId("stamp").textContent = linked ? words.snapshot+" · " + new Date(metadata.time).toLocaleString(activeLocale) : source;
    showWorkers();
    byId("message").textContent = "";
    const info = byId("info");
    info.replaceChildren();
    add(info,"span",words.source+" " + matrix.sourceRevision.slice(0,12) + " · " + (linked ? words.matrix+" " + metadata.digest.slice(0,12) : words.external));
    if (linked) {
        const link = add(info,"a",words.json+" ↗");
        link.href = metadata.base + "impact.json";
        link.target = "_blank";
        link.rel = "noopener";
    }
    setOptions("profile",words.profiles, rows.map(row => row.target.profile));
    setOptions("owner",words.owners, rows.map(row => row.target.owner));
    byId("drawer").close();
    reset();
}
function reset() {
    selected = 0;
    view = 0;
    for (const id of ["query","profile","owner"])
        byId(id).value = "";
    render();
}
function openDrawer(name) {
    const drawer = byId("drawer");
    byId("heading").textContent = name;
    byId("detail").replaceChildren();
    byId("hint").hidden = true;
    if (!drawer.open)
        drawer.showModal();
    drawer.scrollTop = 0;
    return byId("detail");
}
function details(parent, label, object, expanded=false) {
    const section = add(parent,"details");
    section.open = expanded;
    add(section,"summary",label);
    add(section,"pre",JSON.stringify(object,null,2));
    return section;
}
function showEvidence(row,item) {
    const body = openDrawer(item.target);
    button(body,(activeLocale==="ar" ? "→ " : "← ")+words.all,() => showTarget(row),"link");
    add(body,"h2",title(item));
    const line = add(body,"p",undefined,"key");
    add(line,"i","","dot s"+tone(item));
    add(line,"b",statusName(item.status));
    add(line,"span",item.open ? words.open : words.closed,"muted");
    add(body,"p",words.baseline+" · " + statusName(item.baselineDisposition),"muted");
    if (!item.candidate.length)
        add(body,"p",words.absent);
    function renderRecord(record) {
        add(body,"h3",record?.execution || words.evidence);
        if (record?.scope)
            add(body,"p",record.scope).dir = "ltr";
        for (const [label,extra] of Object.entries({Breakpoints:record?.breakpoints,Extended:record?.extended,Injection:record?.injection,Compiler:record?.linkedCompiler,Projects:record?.projects,ABI:record?.checkedAbi,GDB:record?.guestDebugger,Service:record?.finalService,Recovery:record?.recovery})) {
            if (extra?.scope)
                add(body,"p",extra.scope).dir = "ltr";
            if (extra?.sanitizerRuns)
                add(body,"p",label+" · "+words.runs+" "+format(extra.sanitizerRuns)+" · "+format(extra.elapsedMs)+" ms");
        }
        if (linked) {
            const paths = new Set();
            JSON.stringify(record, (key,value) => {
                if (typeof value === "string" && metadata.links.includes(value))
                    paths.add(value);
                return value;
            });
            for (const path of paths) {
                const link = add(body,"a",path + " ↗");
                link.href = metadata.base + "receipts/" + path.split("/").map(encodeURIComponent).join("/");
                link.target = "_blank";
                link.rel = "noopener";
            }
        }
        details(body,words.pins,record);
    }
    for (const record of item.candidate)
        renderRecord(record);

    if (Array.isArray(item.reviewEvidence)) {
        for (const record of item.reviewEvidence) {
            if (typeof record?.sdk !== "string")
                continue;
            const heading = add(body, "h2", words.separateSDK);
            add(heading, "bdi", " · " + record.sdk.slice(0, 8));
            renderRecord(record);
        }
    }
    if (item.earlier.length)
        details(body,words.earlier,item.earlier);
    details(body,words.raw,item);
}
function showTarget(row) {
    const target = row.target;
    const body = openDrawer(target.id);
    add(body,"p",[target.platform,target.architecture,target.abi,target.environment].filter(Boolean).join(" · "));
    details(body,words.capabilities,{...row,items:undefined});
    add(body,"h3",words.operations+" "+format(row.items.length));
    for (const item of row.items) {
        const line = add(body,"div",undefined,"key");
        add(line,"i","","dot s"+tone(item));
        button(line,title(item),() => showEvidence(row,item),"link");
        add(line,"small",statusName(item.status));
    }
}
function cell(parent,row,item,match) {
    const index = tone(item);
    const symbol = ["","","","!","•","J","✓"][index];
    const element = button(parent,symbol,() => showEvidence(row,item),"cell s"+index+(match ? "" : " dim"));
    const label = item.target + " · " + title(item) + " · " + statusName(item.status);
    element.setAttribute("aria-label",label);
    const hint = byId("hint");
    function show() {
        const box = element.getBoundingClientRect();
        hint.textContent = label;
        hint.hidden = false;
        hint.style.left = Math.max(6,Math.min(innerWidth-hint.offsetWidth-8,box.left-12))+"px";
        hint.style.top = Math.max(4,box.top-hint.offsetHeight-8)+"px";
    }
    element.onmouseenter = element.onfocus = show;
    element.onmouseleave = element.onblur = () => hint.hidden = true;
}
function render() {
    const query = byId("query").value.toLowerCase().trim();
    const profile = byId("profile").value;
    const owner = byId("owner").value;
    const tabs = byId("tabs");
    tabs.replaceChildren();
    names.forEach((name,index) => {
        const tab = button(tabs,words[name],() => {
            view = index;
            render();
        });
        tab.setAttribute("aria-pressed",String(view===index));
    });
    const eligible = rows.filter(row => (!profile || profile===row.target.profile) && (!owner || owner===row.target.owner));
    const filtered = eligible.map(row => {
        const targetMatch = Object.values(row.target).join(" ").toLowerCase().includes(query);
        const items = row.items.filter(item => (view!==2 || desktop(item)) &&
            (targetMatch || (item.operation+" "+title(item)+" "+statusName(item.status)+" "+item.status).toLowerCase().includes(query)));
        return {row,items};
    });
    const scope = filtered.flatMap(group => group.items);
    const metrics = byId("metrics");
    metrics.replaceChildren();
    tones.forEach(([status,label],index) => {
        const count = index ? scope.filter(item => item.status===status).length : scope.length;
        if (index>=6 && !count && selected!==index)
            return;
        const metric = button(metrics,"",() => {
            selected = selected===index ? 0 : index;
            render();
        },"metric");
        metric.setAttribute("aria-pressed",String(selected===index));
        const key = add(metric,"span",undefined,"key");
        add(key,"i","","dot s"+index);
        add(key,"span",statusName(status));
        add(metric,"strong",format(count));
    });
    const grid = byId("grid");
    grid.replaceChildren();
    byId("hint").hidden = true;
    const table = add(grid,"table");
    if (view===0)
        table.className = "overview";
    const head = add(add(table,"thead"),"tr");
    const body = add(table,"tbody");
    const headings = view===0 ? [words.target,words.profile,words.core,words.platform,words.desktop,words.matched] :
        view===1 ? [words.target,words.operation,words.status,words.evidence,words.owner] : [words.target];
    const stories = [...new Set(scope.filter(desktop).map(item => item.operation))];
    if (view===2)
        headings.push(...stories.map(key => "#"+key.slice(14)));
    headings.forEach((heading,i) => {
        const th = add(head,"th",heading);
        if (view===2 && i)
            th.title = metadata.stories[stories[i-1]] || heading;
    });
    let matches=0;
    let targets=0;
    for (const {row,items} of filtered) {
        const active = items.filter(item => !selected || tone(item)===selected);
        if (!active.length)
            continue;
        matches += active.length;
        targets++;
        const target = row.target;
        function start() {
            const tr = add(body,"tr");
            const th = add(tr,"th");
            button(th,target.id,() => showTarget(row),"link");
            return tr;
        }
        if (view===1) {
            for (const item of active) {
                const tr = start();
                button(add(tr,"td"),title(item),() => showEvidence(row,item),"link");
                const status = add(add(tr,"td"),"div",undefined,"key");
                add(status,"i","","dot s"+tone(item));
                add(status,"span",statusName(item.status));
                add(tr,"td",item.candidate.length ? item.candidate.map(record => record?.execution || "Recorded").join(", ") : "—");
                add(tr,"td",target.owner);
            }
            continue;
        }
        const tr = start();
        if (view===2) {
            for (const key of stories) {
                const item = row.items.find(entry => entry.operation===key);
                const td = add(tr,"td");
                if (item)
                    cell(td,row,item,active.includes(item));
            }
            continue;
        }
        const profileCell = add(tr,"td",target.profile);
        add(profileCell,"small",target.owner+" · "+(target.platform || target.route));
        for (const kind of ["core","platform","desktop"]) {
            const slot = add(tr,"td",undefined,kind==="desktop" ? "desktop" : "group");
            slot.dataset.label = words[kind];
            const group = row.items.filter(item => {
                if (desktop(item))
                    return kind==="desktop";
                return kind===(core.has(item.operation) ? "core" : "platform");
            });
            if (!group.length)
                add(slot,"span","—","muted");
            else {
                const strip = add(slot,"div",undefined,"cells");
                for (const item of group)
                    cell(strip,row,item,active.includes(item));
            }
        }
        add(tr,"td",format(active.length)+" / "+format(row.items.length),"number");
    }
    byId("count").textContent = words.operations+" "+format(matches)+" · "+words.targets+" "+format(targets);
    if (!matches)
        add(grid,"p",words.empty,"empty");
    byId("legend").textContent = view===0 ? words.helpTiles : words.helpOperations;
    grid.scrollTo(0,0);
}
byId("query").oninput = render;
byId("owner").onchange = byId("profile").onchange = render;
byId("clear").onclick = reset;
byId("close").onclick = () => byId("drawer").close();
byId("grid").onscroll = () => byId("hint").hidden = true;
byId("load").onclick = () => byId("file").click();
let latestSelection = 0;
async function openFile(file) {
    const selection = ++latestSelection;
    try {
        if (file.size > 20000000)
            throw Error("Select a matrix JSON under 20 MB.");
        const contents = await file.text();
        if (selection === latestSelection)
            drawSnapshot(JSON.parse(contents), file.name);
    } catch (error) {
        if (selection === latestSelection)
            byId("message").textContent = words.invalid;
    }
}
byId("file").onchange = event => {
    const file = event.target.files[0];
    if (file)
        openFile(file);
    event.target.value = "";
};
byId("refresh").onclick = () => location.reload();
setupLanguages();
drawSnapshot(embedded);

function showWorkers() {
    const area = byId("workers");
    area.replaceChildren();
    if (linked && metadata.workers?.locked) {
        add(area,"small","DockPipe · " + new Date(metadata.workers.time).toLocaleString(activeLocale));
        add(area,"b",words.locked);
        return;
    }
    if (!linked || !metadata.workers?.jobs.length)
        return;
    add(area,"small","DockPipe · " + new Date(metadata.workers.time).toLocaleString(activeLocale));
    for (const job of metadata.workers.jobs) {
        const entry = add(area,"span");
        add(entry,"i","");
        add(entry,"b",job.node);
        add(entry,"span",job.phase.replaceAll("-"," ")+" · "+(words[job.status] || job.status));
    }
}
