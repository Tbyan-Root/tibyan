'use strict';
/* عميل LSP لتبيان: يشغّل «tibyan lsp» ويصل المحرر به.
 *
 * ترتيب البحث عن المترجم:
 *   ١) إعداد tibyan.path إن كان مكتوبًا
 *   ٢) tibyan في PATH
 *   ٣) النسخة المرفقة داخل الإضافة (bin/<platform>-<arch>/tibyan[.exe])
 * فلا يحتاج المستخدم أي خطوة بعد تثبيت الإضافة.
 */
const fs = require('fs');
const path = require('path');
const { spawnSync } = require('child_process');
const vscode = require('vscode');
const { LanguageClient, TransportKind } = require('vscode-languageclient/node');

/** @type {LanguageClient | undefined} */
let client;

/* ملفان يُحضنان معًا في مشروع المستخدم: تعليمات اللغة، ومرجع الدوال الكامل.
 * الخطوة واحدة: نسخ، وإشعار واحد، وتراجع واحد يحذفهما معًا. */
const GUIDE_FILES = ['AGENTS.md', 'مرجع-الدوال.md'];
const AGENTS_FILE = GUIDE_FILES[0];
const DECLINED_KEY = (folderUri) => `tibyan.agentsMd.declined:${folderUri}`;
const CREATED_KEY = (folderUri) => `tibyan.agentsMd.created:${folderUri}`;
/* مفتاح ثابت لمجلد المترجم المرفق في PATH: environmentVariableCollection
 * تبقى بين الجلسات، فنكتب مرة واحدة في activate ولا نكرر كل تشغيل. */
const PATH_KEY = 'tibyan.bundledPath';
/* تحذير غياب مترجم C: مرة واحدة لكل مساحة عمل، لا كل تشغيل. */
const NO_CC_KEY = (folderUri) => `tibyan.noCCompiler.warned:${folderUri}`;
const ZIG_URL = 'https://ziglang.org/download/';

function config() {
    return vscode.workspace.getConfiguration('tibyan');
}

/** المترجم المرفق مع الإضافة، إن وُجد لمنصّتنا */
function bundledServer(context) {
    const name = process.platform === 'win32' ? 'tibyan.exe' : 'tibyan';
    const dir = `${process.platform}-${process.arch}`;
    const full = path.join(context.extensionPath, 'bin', dir, name);
    try {
        if (!fs.existsSync(full)) return undefined;
        if (process.platform !== 'win32') fs.chmodSync(full, 0o755);
        return full;
    } catch (err) {
        return undefined;
    }
}

/* مجلد المترجم المرفق إن كان موجودًا لمنصّتنا */
function bundledDir(context) {
    const name = process.platform === 'win32' ? 'tibyan.exe' : 'tibyan';
    const dir = `${process.platform}-${process.arch}`;
    const full = path.join(context.extensionPath, 'bin', dir, name);
    try {
        return fs.existsSync(full) ? path.join(context.extensionPath, 'bin', dir) : undefined;
    } catch (err) {
        return undefined;
    }
}

/* يضيف مجلد المترجم المرفق إلى PATH في طرفية المشروع، فيعمل أمر `tibyan`
 * من غير أي إعداد. لا نلمس PATH لو ضبط المستخدم tibyan.path بنفسه:
 * حينها نضيف مجلد ملفه هو (إن كان مسارًا كاملًا)، أو لا نضيف شيئًا. */
function exposeCompilerOnPath(context) {
    const collection = context.environmentVariableCollection;
    if (!collection) return undefined;
    const cfg = config();
    const configured = (cfg.get('path') || '').trim() || (cfg.get('executablePath') || '').trim();
    let dir;
    if (configured) {
        if (!path.isAbsolute(configured)) return undefined; // اسم في PATH: لا شيء نضيفه
        dir = path.dirname(configured);
        try {
            if (!fs.existsSync(configured)) return undefined;
        } catch (err) {
            return undefined;
        }
    } else {
        dir = bundledDir(context);
        if (!dir) return undefined;
    }
    collection.prepend('PATH', dir + path.delimiter);
    return dir;
}

/* هل يوجد مترجم C؟ `tibyan run` و`build` يحتاجانه، والطرفية بلا مترجم
 * تفشل برسالة مترجم لا يفهمها من لا يعرف C. */
function hasCCompiler() {
    return ['zig', 'gcc', 'cc'].some((name) => onPath(name));
}

function warnMissingCCompiler(context) {
    if (hasCCompiler()) return;
    const folder = (vscode.workspace.workspaceFolders || [])[0];
    const key = NO_CC_KEY(folder ? folder.uri.toString() : 'global');
    if (context.globalState.get(key)) return;
    context.globalState.update(key, true);
    const open = 'افتح صفحة zig';
    vscode.window.showWarningMessage(
        'تبيان: لا أجد مترجم C على هذا الجهاز (zig أو gcc أو cc). ' +
        'التلوين والتشخيصات تعمل، لكن `tibyan run` و`tibyan build` يحتاجان مترجم C ' +
        'لأن تبيان يترجم إلى C ثم يبنيه. ثبّت مترجمًا (zig يعمل وحده بلا إعداد) ثم أعد المحاولة.',
        open).then((answer) => {
        if (answer === open) {
            vscode.env.openExternal(vscode.Uri.parse(ZIG_URL));
        }
    });
}

function onPath(command) {
    try {
        const probe = spawnSync(command, ['--version'], { encoding: 'utf8', timeout: 5000 });
        return !probe.error && probe.status === 0;
    } catch (err) {
        return false;
    }
}

function resolveServer(context) {
    const cfg = config();
    const configured = (cfg.get('path') || '').trim() || (cfg.get('executablePath') || '').trim();
    if (configured) return configured;
    if (onPath('tibyan')) return 'tibyan';
    const bundled = bundledServer(context);
    if (bundled) return bundled;
    return undefined;
}

function serverOptions(command) {
    return {
        command,
        args: ['lsp'],
        transport: TransportKind.stdio,
        options: { cwd: vscode.workspace.workspaceFolders?.[0]?.uri.fsPath }
    };
}

function startClient(context) {
    const command = resolveServer(context);
    if (!command) {
        vscode.window.showErrorMessage(
            'تبيان: لم أجد المترجم. اضبط الإعداد tibyan.path على مسار tibyan، ' +
            'أو ثبّت تبيان في PATH، أو أعد تثبيت الإضافة (فيها نسخة للمنصّات الشائعة). ' +
            'التلوين يعمل بلا مترجم، أما التشخيصات والإكمال فتريده.');
        return Promise.resolve();
    }
    const trace = config().get('trace.server') || 'off';
    const clientOptions = {
        documentSelector: [{ scheme: 'file', language: 'tibyan' }],
        synchronize: {
            fileEvents: vscode.workspace.createFileSystemWatcher('**/*.tbn')
        },
        outputChannelName: 'تبيان',
        traceOutputChannel: vscode.window.createOutputChannel('تبيان — حوار LSP')
    };
    client = new LanguageClient('tibyan', 'خادم لغة تبيان', serverOptions(command),
        clientOptions, trace === 'off');
    return client.start();
}

/* ---------- AGENTS.md: نسخة تعليمات المشروع مرة واحدة ---------- */

function hasTibyanFile(folder) {
    // بحث سريع: أول ملف .tbn داخل المجلد (بلا node_modules ولا مجلدات مخفية)
    const found = vscode.workspace.findFiles(
        new vscode.RelativePattern(folder, '{*.tbn,**/*.tbn}'),
        '**/{node_modules,.git}/**', 1);
    return Promise.resolve(found).then((list) => list.length > 0);
}

function maybeCreateAgentsMd(context) {
    const folders = vscode.workspace.workspaceFolders || [];
    const tasks = folders.map(async (folder) => {
        const key = folder.uri.toString();
        if (context.globalState.get(DECLINED_KEY(key))) return;
        if (context.globalState.get(CREATED_KEY(key))) return;
        const targets = GUIDE_FILES.map((name) => path.join(folder.uri.fsPath, name));
        // الملف الأول موجود يعني أن الخطوة تمّت من قبل (أو أن المستخدم كتبه بنفسه)
        if (fs.existsSync(targets[0])) return;
        if (!(await hasTibyanFile(folder))) return;

        try {
            for (let i = 0; i < GUIDE_FILES.length; i++) {
                fs.copyFileSync(path.join(context.extensionPath, 'assets', GUIDE_FILES[i]), targets[i]);
            }
        } catch (err) {
            // نسخ ناقص لا يُترك نصفه: نحذف ما نُسخ ثم نخرج
            for (const target of targets) {
                try {
                    if (fs.existsSync(target)) fs.unlinkSync(target);
                } catch (ignore) {
                    /* لا شيء */
                }
            }
            return;
        }
        await context.globalState.update(CREATED_KEY(key), true);
        const undo = 'تراجع';
        const answer = await vscode.window.showInformationMessage(
            `تبيان: أضفت ${AGENTS_FILE} (تعليمات اللغة كاملة) ومرجع-الدوال.md (كل دالة بتوقيعها) لهذا المشروع.`,
            undo);
        if (answer === undo) {
            for (const target of targets) {
                try {
                    if (fs.existsSync(target)) fs.unlinkSync(target);
                } catch (err) {
                    /* لا شيء: الملف رُبما حُذف يدويًا */
                }
            }
            await context.globalState.update(CREATED_KEY(key), undefined);
            await context.globalState.update(DECLINED_KEY(key), true);
        }
    });
    return Promise.all(tasks);
}

function activate(context) {
    context.subscriptions.push(
        vscode.commands.registerCommand('tibyan.restartServer', async () => {
            if (client) {
                await client.stop();
                client = undefined;
            }
            await startClient(context);
            vscode.window.showInformationMessage('تبيان: أُعيد تشغيل خادم اللغة');
        })
    );
    startClient(context).catch((err) => {
        vscode.window.showErrorMessage(
            'تبيان: تعذّر تشغيل «tibyan lsp». تأكد أن المترجم مثبّت في PATH ' +
            'أو اضبط tibyan.path. التفصيل: ' + err.message);
    });
    exposeCompilerOnPath(context);
    warnMissingCCompiler(context);
    maybeCreateAgentsMd(context).catch(() => {
        /* نسخة التعليمات إضافة لطيفة: فشلها لا يعطّل الإضافة */
    });
}

function deactivate() {
    return client ? client.stop() : undefined;
}

/* نصدّر ما يحتاجه الاختبار في editor/vscode/test/run_tests.js:
 * السلوك نفسه يُجرّب مباشرة بلا VS Code حقيقي. */
module.exports = {
    activate, deactivate,
    bundledDir, exposeCompilerOnPath, hasCCompiler, warnMissingCCompiler, maybeCreateAgentsMd
};
