'use strict';
/* عميل LSP بسيط لتبيان: يشغّل «tibyan lsp» ويصل المحرر به.
 * لا خطوة بناء: الملف جافاسكربت عادي، فـF5 يعمل بعد npm install وحده. */
const vscode = require('vscode');
const { LanguageClient, TransportKind } = require('vscode-languageclient/node');

/** @type {LanguageClient | undefined} */
let client;

function serverOptions(command) {
    return {
        command,
        args: ['lsp'],
        transport: TransportKind.stdio,
        options: { cwd: vscode.workspace.workspaceFolders?.[0]?.uri.fsPath }
    };
}

function startClient(context) {
    const command = vscode.workspace.getConfiguration('tibyan').get('executablePath') || 'tibyan';
    const trace = vscode.workspace.getConfiguration('tibyan').get('trace.server') || 'off';
    const clientOptions = {
        documentSelector: [{ scheme: 'file', language: 'tibyan' }],
        synchronize: {
            fileEvents: vscode.workspace.createFileSystemWatcher('**/*.tbn')
        },
        outputChannelName: 'تبيان',
        traceOutputChannel: vscode.window.createOutputChannel('تبيان — حوار LSP'),
        middleware: {
            // لا شيء بعد؛ مكان جاهز لتعديل الطلبات لاحقًا
        }
    };
    client = new LanguageClient('tibyan', 'خادم لغة تبيان', serverOptions(command),
        clientOptions, trace === 'off');
    return client.start();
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
            'أو اضبط tibyan.executablePath. التفصيل: ' + err.message);
    });
}

function deactivate() {
    return client ? client.stop() : undefined;
}

module.exports = { activate, deactivate };
