'use strict';
/* اختبارات إضافة VS Code بلا VS Code: نُحمّل extension.js بموديول `vscode`
 * مزيّف، فنجرّب السلوك الحقيقي (نسخ الملفات، التراجع، PATH، تحذير المترجم)
 * في عملية Node عادية تعمل في أي CI.
 *
 * التشغيل: node editor/vscode/test/run_tests.js
 */
const assert = require('assert');
const fs = require('fs');
const os = require('os');
const path = require('path');
const Module = require('module');

const EXT_ROOT = path.resolve(__dirname, '..');
let pass = 0, fail = 0;
function ok(name, cond, detail) {
    if (cond) { pass++; console.log('ok - ' + name); }
    else { fail++; console.log('FAIL - ' + name + (detail ? ' (' + detail + ')' : '')); }
}

/* ---------- بيئة مزيّفة ---------- */
function makeEnv(opts) {
    opts = opts || {};
    const state = {
        copied: [], infos: [], warnings: [], errors: [], prepends: [], opened: [],
        global: new Map(), memento: {}
    };
    const folders = opts.folders || [];
    const vscode = {
        workspace: {
            workspaceFolders: folders,
            getConfiguration: () => ({
                get: (key) => {
                    const cfg = opts.config || {};
                    return Object.prototype.hasOwnProperty.call(cfg, key) ? cfg[key] : '';
                }
            }),
            findFiles: () => Promise.resolve(opts.tbnFiles || []),
            createFileSystemWatcher: () => ({ dispose() {} })
        },
        window: {
            showInformationMessage: (msg, ...items) => {
                state.infos.push(msg);
                const answer = opts.infoAnswer;
                return Promise.resolve(answer && items.includes(answer) ? answer : undefined);
            },
            showWarningMessage: (msg, ...items) => {
                state.warnings.push(msg);
                const answer = opts.warningAnswer;
                return Promise.resolve(answer && items.includes(answer) ? answer : undefined);
            },
            showErrorMessage: (msg) => { state.errors.push(msg); return Promise.resolve(undefined); },
            createOutputChannel: () => ({ appendLine() {}, dispose() {} })
        },
        commands: { registerCommand: () => ({ dispose() {} }) },
        env: { openExternal: (uri) => { state.opened.push(uri.toString()); return Promise.resolve(true); } },
        Uri: { parse: (s) => ({ toString: () => s, fsPath: s }), file: (s) => ({ toString: () => 'file://' + s, fsPath: s }) },
        RelativePattern: function (folder, pattern) { this.folder = folder; this.pattern = pattern; },
        StatusBarAlignment: { Left: 1 }
    };
    const context = {
        extensionPath: opts.extensionPath || EXT_ROOT,
        subscriptions: [],
        globalState: {
            get: (k) => state.global.get(k),
            update: (k, v) => {
                if (v === undefined || v === null) state.global.delete(k);
                else state.global.set(k, v);
                return Promise.resolve();
            }
        },
        environmentVariableCollection: {
            prepend: (name, value) => state.prepends.push([name, value])
        }
    };
    return { vscode, context, state };
}

function loadExtension(env, spawnStatus) {
    const origLoad = Module._load;
    Module._load = function (request, parent, isMain) {
        if (request === 'vscode') return env.vscode;
        if (request === 'vscode-languageclient/node') {
            return {
                TransportKind: { stdio: 1 },
                LanguageClient: class {
                    constructor() { this.started = false; }
                    start() { this.started = true; return Promise.resolve(); }
                    stop() { return Promise.resolve(); }
                }
            };
        }
        if (request === 'child_process') {
            return {
                spawnSync: (cmd) => {
                    if (spawnStatus && spawnStatus[cmd] === false) return { error: new Error('ENOENT') };
                    return { status: 0 };
                }
            };
        }
        return origLoad.apply(this, arguments);
    };
    const target = path.join(EXT_ROOT, 'src', 'extension.js');
    delete require.cache[require.resolve(target)];
    const mod = require(target);
    Module._load = origLoad;
    return mod;
}

function tmpWorkspace(prefix) {
    const dir = fs.mkdtempSync(path.join(os.tmpdir(), prefix));
    return dir;
}

function wait(ms) {
    return new Promise((r) => setTimeout(r, ms || 60));
}

/* ---------- الاختبارات ---------- */
async function testCopiesBothFilesAndUndoRemovesThem() {
    const ws = tmpWorkspace('tibyan-ws-');
    fs.writeFileSync(path.join(ws, 'برنامج.tbn'), 'اطبع(١)\n');
    const env = makeEnv({
        folders: [{ uri: { fsPath: ws, toString: () => 'file://' + ws } }],
        tbnFiles: [path.join(ws, 'برنامج.tbn')]
    });
    const ext = loadExtension(env, { zig: false, gcc: true, cc: true });
    await ext.maybeCreateAgentsMd(env.context);
    const agents = path.join(ws, 'AGENTS.md');
    const ref = path.join(ws, 'مرجع-الدوال.md');
    ok('ينسخ AGENTS.md', fs.existsSync(agents));
    ok('ينسخ مرجع-الدوال.md معه', fs.existsSync(ref));
    ok('نسخة المرجع مطابقة للموجود في الإضافة',
        fs.readFileSync(ref, 'utf8') === fs.readFileSync(path.join(EXT_ROOT, 'assets', 'مرجع-الدوال.md'), 'utf8'));
    ok('إشعار واحد للخطوتين', env.state.infos.length === 1, env.state.infos.length + ' إشعار');
    fs.rmSync(ws, { recursive: true, force: true });
}

async function testUndoRemovesBothFiles() {
    const ws = tmpWorkspace('tibyan-ws-');
    fs.writeFileSync(path.join(ws, 'برنامج.tbn'), 'اطبع(١)\n');
    const env = makeEnv({
        folders: [{ uri: { fsPath: ws, toString: () => 'file://' + ws } }],
        tbnFiles: [path.join(ws, 'برنامج.tbn')],
        infoAnswer: 'تراجع'
    });
    const ext = loadExtension(env, { gcc: true });
    await ext.maybeCreateAgentsMd(env.context);
    await wait();
    const agents = path.join(ws, 'AGENTS.md');
    const ref = path.join(ws, 'مرجع-الدوال.md');
    ok('التراجع يحذف الملفين', !fs.existsSync(agents) && !fs.existsSync(ref));
    const key = 'file://' + ws;
    ok('الرفض يُسجَّل بعد التراجع', env.context.globalState.get('tibyan.agentsMd.declined:' + key) === true);
    await ext.maybeCreateAgentsMd(env.context);
    ok('لا نسخ بعد الرفض', !fs.existsSync(agents) && !fs.existsSync(ref));
    fs.rmSync(ws, { recursive: true, force: true });
}

async function testSkipsWhenFileExists() {
    const ws = tmpWorkspace('tibyan-ws-');
    fs.writeFileSync(path.join(ws, 'برنامج.tbn'), 'اطبع(١)\n');
    fs.writeFileSync(path.join(ws, 'AGENTS.md'), 'ملفي\n');
    const env = makeEnv({
        folders: [{ uri: { fsPath: ws, toString: () => 'file://' + ws } }],
        tbnFiles: [path.join(ws, 'برنامج.tbn')]
    });
    const ext = loadExtension(env, { gcc: true });
    await ext.maybeCreateAgentsMd(env.context);
    ok('لا يلمس AGENTS.md الموجود', fs.readFileSync(path.join(ws, 'AGENTS.md'), 'utf8') === 'ملفي\n');
    ok('ولا ينسخ المرجع وحده', !fs.existsSync(path.join(ws, 'مرجع-الدوال.md')));
    ok('ولا يعرض إشعارًا', env.state.infos.length === 0);
    fs.rmSync(ws, { recursive: true, force: true });
}

async function testSkipsFolderWithoutTibyanFiles() {
    const ws = tmpWorkspace('tibyan-ws-');
    const env = makeEnv({ folders: [{ uri: { fsPath: ws, toString: () => 'file://' + ws } }], tbnFiles: [] });
    const ext = loadExtension(env, { gcc: true });
    await ext.maybeCreateAgentsMd(env.context);
    ok('مجلد بلا .tbn لا يُضاف إليه شيء', !fs.existsSync(path.join(ws, 'AGENTS.md')));
    fs.rmSync(ws, { recursive: true, force: true });
}

function testPathPrepend() {
    // ١) المترجم المرفق موجود: نضيف مجلده مرة واحدة
    const env = makeEnv({});
    const ext = loadExtension(env, { gcc: true });
    const dir = ext.exposeCompilerOnPath(env.context);
    const bundled = path.join(EXT_ROOT, 'bin', `${process.platform}-${process.arch}`);
    if (fs.existsSync(path.join(bundled, process.platform === 'win32' ? 'tibyan.exe' : 'tibyan'))) {
        ok('PATH يأخذ مجلد المترجم المرفق', dir === bundled && env.state.prepends.length === 1,
            JSON.stringify([dir, env.state.prepends]));
        ok('القيمة = المجلد + فاصل المسار',
            env.state.prepends[0][1] === bundled + path.delimiter);
    } else {
        ok('لا مترجم مرفق لهذه المنصة: لا prepend', dir === undefined && env.state.prepends.length === 0);
    }

    // ٢) tibyan.path مضبوط على ملف موجود: نضيف مجلده هو
    const tmp = tmpWorkspace('tibyan-bin-');
    const fake = path.join(tmp, process.platform === 'win32' ? 'tibyan.exe' : 'tibyan');
    fs.writeFileSync(fake, '#!/bin/sh\n');
    const env2 = makeEnv({ config: { path: fake } });
    const ext2 = loadExtension(env2, { gcc: true });
    const dir2 = ext2.exposeCompilerOnPath(env2.context);
    ok('مسار مضبوط: نضيف مجلده لا مجلد الإضافة', dir2 === tmp && env2.state.prepends[0][1] === tmp + path.delimiter);

    // ٣) tibyan.path اسم في PATH: لا نلمس PATH
    const env3 = makeEnv({ config: { path: 'tibyan' } });
    const ext3 = loadExtension(env3, { gcc: true });
    ok('اسم في PATH: لا prepend', ext3.exposeCompilerOnPath(env3.context) === undefined && env3.state.prepends.length === 0);

    // ٤) tibyan.path يشير إلى ملف غير موجود: لا نضيف شيئًا
    const env4 = makeEnv({ config: { path: path.join(tmp, 'غير-موجود') } });
    const ext4 = loadExtension(env4, { gcc: true });
    ok('ملف غير موجود: لا prepend', ext4.exposeCompilerOnPath(env4.context) === undefined && env4.state.prepends.length === 0);
    fs.rmSync(tmp, { recursive: true, force: true });
}

function testCCompilerWarning() {
    const ws = tmpWorkspace('tibyan-ws-');
    const folders = [{ uri: { fsPath: ws, toString: () => 'file://' + ws } }];

    // لا مترجم C: تحذير واحد مع زر zig
    const env = makeEnv({ folders });
    const ext = loadExtension(env, { zig: false, gcc: false, cc: false });
    ok('hasCCompiler = خطأ حين لا مترجم', ext.hasCCompiler() === false);
    ext.warnMissingCCompiler(env.context);
    ok('تحذير واحد عند غياب المترجم', env.state.warnings.length === 1, env.state.warnings.length + '');
    ok('التحذير يذكر تبيان ومترجم C',
        /مترجم C/.test(env.state.warnings[0]) && /tibyan run/.test(env.state.warnings[0]));
    ext.warnMissingCCompiler(env.context);
    ok('لا يتكرر التحذير في نفس مساحة العمل', env.state.warnings.length === 1);

    // زر zig يفتح الصفحة
    const env2 = makeEnv({ folders, warningAnswer: 'افتح صفحة zig' });
    const ext2 = loadExtension(env2, { zig: false, gcc: false, cc: false });
    ext2.warnMissingCCompiler(env2.context);
    return wait().then(() => {
        ok('زر zig يفتح ziglang.org', env2.state.opened.some((u) => u.indexOf('ziglang.org') !== -1),
            JSON.stringify(env2.state.opened));
        // مترجم موجود: لا تحذير
        const env3 = makeEnv({ folders });
        const ext3 = loadExtension(env3, { gcc: true });
        ok('hasCCompiler = صح حين يوجد gcc', ext3.hasCCompiler() === true);
        ext3.warnMissingCCompiler(env3.context);
        ok('لا تحذير حين يوجد مترجم', env3.state.warnings.length === 0);
        fs.rmSync(ws, { recursive: true, force: true });
    });
}

async function main() {
    const manifest = JSON.parse(fs.readFileSync(path.join(EXT_ROOT, 'package.json'), 'utf8'));
    // الإصدار ليس رقمًا مثبّتًا في الاختبار: يُقارن بأحدث حزمة vsix في المجلد،
    // فاختبارٌ يبقى معناه بعد كل رفع، ويفشل إن رُفع البيان ولم تُعد الحزمة.
    const newestVsix = (() => {
        const files = fs.readdirSync(EXT_ROOT).filter((f) => /^tibyan-\d+\.\d+\.\d+\.vsix$/.test(f));
        if (!files.length) return null;
        const parts = (f) => f.slice('tibyan-'.length, -'.vsix'.length).split('.').map(Number);
        const cmp = (a, b) => { const pa = parts(a), pb = parts(b); for (let i = 0; i < 3; i++) { if (pa[i] !== pb[i]) return pa[i] - pb[i]; } return 0; };
        return parts(files.sort(cmp)[files.length - 1]).join('.');
    })();
    ok('إصدار الإضافة يطابق أحدث vsix', newestVsix !== null && manifest.version === newestVsix,
        manifest.version + ' / ' + newestVsix);
    ok('إصدار الإضافة رقم صحيح x.y.z', /^\d+\.\d+\.\d+$/.test(manifest.version), manifest.version);
    const assets = path.join(EXT_ROOT, 'assets');
    ok('assets فيه AGENTS.md', fs.existsSync(path.join(assets, 'AGENTS.md')));
    ok('assets فيه مرجع-الدوال.md', fs.existsSync(path.join(assets, 'مرجع-الدوال.md')));
    const ignore = fs.existsSync(path.join(EXT_ROOT, '.vscodeignore'))
        ? fs.readFileSync(path.join(EXT_ROOT, '.vscodeignore'), 'utf8') : '';
    ok('.vscodeignore لا يستثني assets', !/assets/.test(ignore), ignore);

    await testCopiesBothFilesAndUndoRemovesThem();
    await testUndoRemovesBothFiles();
    await testSkipsWhenFileExists();
    await testSkipsFolderWithoutTibyanFiles();
    testPathPrepend();
    await testCCompilerWarning();

    console.log('---');
    console.log(`passed: ${pass}, failed: ${fail}`);
    if (fail) process.exit(1);
}

main().catch((err) => {
    console.log('FAIL - انهيار غير متوقع: ' + (err && err.stack ? err.stack : err));
    console.log('---');
    console.log(`passed: ${pass}, failed: ${fail + 1}`);
    process.exit(1);
});
