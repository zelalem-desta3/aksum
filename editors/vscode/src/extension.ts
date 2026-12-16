import * as vscode from 'vscode';
import {
    LanguageClient,
    LanguageClientOptions,
    ServerOptions,
    TransportKind
} from 'vscode-languageclient/node';

let client: LanguageClient | undefined;

function getAksumExecutable(): string {
    const cfg = vscode.workspace.getConfiguration('aksum');
    return cfg.get<string>('executablePath', 'aksum') || 'aksum';
}

function startLanguageClient(context: vscode.ExtensionContext): void {
    const command = getAksumExecutable();
    const serverOptions: ServerOptions = {
        run: { command, args: ['lsp'], transport: TransportKind.stdio },
        debug: { command, args: ['lsp'], transport: TransportKind.stdio }
    };

    const clientOptions: LanguageClientOptions = {
        documentSelector: [
            { scheme: 'file', language: 'aksum' },
            { scheme: 'untitled', language: 'aksum' }
        ],
        synchronize: {
            fileEvents: vscode.workspace.createFileSystemWatcher('**/*.{ኣክ,ak,aks,aksum,አክ}')
        }
    };

    client = new LanguageClient(
        'aksumLanguageServer',
        'AKSUM Language Server',
        serverOptions,
        clientOptions
    );

    context.subscriptions.push(client);
    client.start().catch((err: unknown) => {
        vscode.window.showErrorMessage(`Failed to start AKSUM LSP (${command} lsp): ${String(err)}`);
    });
}

class AksumDebugAdapterFactory implements vscode.DebugAdapterDescriptorFactory {
    createDebugAdapterDescriptor(
        _session: vscode.DebugSession
    ): vscode.ProviderResult<vscode.DebugAdapterDescriptor> {
        const command = getAksumExecutable();
        return new vscode.DebugAdapterExecutable(command, ['dap']);
    }
}

function runAksumTask(subcommand: string): void {
    const command = getAksumExecutable();
    const cfg = vscode.workspace.getConfiguration('aksum');
    const backend = cfg.get<string>('backend', 'native');
    const target = cfg.get<string>('target', 'x86_64-linux-gnu');
    const args = subcommand === 'build'
        ? [subcommand, '--backend', backend, '--target', target]
        : [subcommand];

    const exec = new vscode.ProcessExecution(command, args);
    const task = new vscode.Task(
        { type: 'aksum', command: subcommand },
        vscode.TaskScope.Workspace,
        `AKSUM ${subcommand}`,
        'aksum',
        exec
    );
    vscode.tasks.executeTask(task);
}

export function activate(context: vscode.ExtensionContext): void {
    startLanguageClient(context);

    context.subscriptions.push(
        vscode.debug.registerDebugAdapterDescriptorFactory(
            'aksum',
            new AksumDebugAdapterFactory()
        )
    );

    context.subscriptions.push(
        vscode.commands.registerCommand('aksum.restartLsp', async () => {
            if (client) {
                await client.stop();
                client = undefined;
            }
            startLanguageClient(context);
            vscode.window.showInformationMessage('AKSUM Language Server restarted.');
        }),
        vscode.commands.registerCommand('aksum.buildProject', () => runAksumTask('build')),
        vscode.commands.registerCommand('aksum.testProject', () => runAksumTask('test'))
    );
}

export function deactivate(): Thenable<void> | undefined {
    return client ? client.stop() : undefined;
}
