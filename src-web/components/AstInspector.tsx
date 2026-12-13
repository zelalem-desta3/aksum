import { ASTNode } from '../compiler/types';

export function AstInspector({ node, depth = 0 }: { node: ASTNode; depth?: number }) {
  const indent = depth * 16;

  const renderLabel = () => {
    switch (node.kind) {
      case 'Program':
        return (
          <span className="text-amber-400 font-semibold">
            Program ({node.functions.length} fn, {node.structs.length} struct,{' '}
            {node.enums.length} enum, {node.statements.length} stmt)
          </span>
        );
      case 'Function':
        return (
          <span className="text-sky-400">
            Function <span className="text-emerald-300">{node.name}</span>(
            {node.params.map((p) => `${p.name}: ${p.paramType}`).join(', ')}) :{' '}
            <span className="text-cyan-300">{node.returnType}</span>
          </span>
        );
      case 'StructDecl':
        return (
          <span className="text-teal-300">
            StructDecl <span className="text-white">{node.name}</span> (
            {node.fields.map((f) => `${f.name}: ${f.fieldType}`).join(', ')})
          </span>
        );
      case 'EnumDecl':
        return (
          <span className="text-teal-300">
            EnumDecl <span className="text-white">{node.name}</span> (
            {node.variants.join(', ')})
          </span>
        );
      case 'Block':
        return <span className="text-slate-400">Block ({node.statements.length})</span>;
      case 'VarDecl':
        return (
          <span className="text-cyan-300">
            {node.isMutable ? 'VarDecl' : 'ConstDecl'}{' '}
            <span className="text-white">{node.name}</span>
            {node.declaredType ? `: ${node.declaredType}` : ''}
          </span>
        );
      case 'Assign': {
        const targetLabel =
          node.target.kind === 'VarTarget'
            ? node.target.name
            : node.target.kind === 'IndexTarget'
              ? '[index]'
              : `.${node.target.property}`;
        return (
          <span className="text-cyan-300">
            Assign <span className="text-white">{targetLabel}</span> {node.operator}
          </span>
        );
      }
      case 'Return':
        return <span className="text-rose-400">Return</span>;
      case 'Defer':
        return <span className="text-amber-300">Defer</span>;
      case 'If':
        return <span className="text-amber-300">If</span>;
      case 'While':
        return <span className="text-amber-300">While</span>;
      case 'For':
        return <span className="text-amber-300">For</span>;
      case 'ForIn':
        return (
          <span className="text-amber-300">
            ForIn <span className="text-white">{node.variable}</span>
          </span>
        );
      case 'Switch':
        return <span className="text-amber-300">Switch ({node.cases.length} cases)</span>;
      case 'Break':
        return <span className="text-rose-300">Break</span>;
      case 'Continue':
        return <span className="text-rose-300">Continue</span>;
      case 'Call':
        return (
          <span className="text-emerald-400">
            Call <span className="text-white">{node.callee}</span>({node.args.length})
          </span>
        );
      case 'ArrayLiteral':
        return <span className="text-sky-300">ArrayLiteral ({node.elements.length})</span>;
      case 'IndexExpr':
        return <span className="text-sky-300">IndexExpr</span>;
      case 'StructLiteral':
        return (
          <span className="text-teal-300">
            StructLiteral <span className="text-white">{node.structName}</span>
          </span>
        );
      case 'MemberExpr':
        return (
          <span className="text-teal-200">
            MemberExpr <span className="text-white">.{node.property}</span>
          </span>
        );
      case 'BinaryOp':
        return <span className="text-orange-300">BinaryOp ({node.op})</span>;
      case 'UnaryOp':
        return <span className="text-orange-300">UnaryOp ({node.op})</span>;
      case 'Integer':
        return <span className="text-lime-300">Integer ({node.value})</span>;
      case 'Float':
        return <span className="text-lime-300">Float ({node.value})</span>;
      case 'String':
        return <span className="text-yellow-200">String ({JSON.stringify(node.value)})</span>;
      case 'Char':
        return <span className="text-yellow-200">Char ({JSON.stringify(node.value)})</span>;
      case 'Bool':
        return <span className="text-cyan-300">Bool ({String(node.value)})</span>;
      case 'Identifier':
        return <span className="text-slate-200">Identifier ({node.name})</span>;
    }
  };

  const children: ASTNode[] = [];
  if (node.kind === 'Program') {
    children.push(...node.structs, ...node.enums, ...node.statements, ...node.functions);
  } else if (node.kind === 'Function') {
    children.push(node.body);
  } else if (node.kind === 'Block') {
    children.push(...node.statements);
  } else if (node.kind === 'VarDecl' && node.init) {
    children.push(node.init);
  } else if (node.kind === 'Assign') {
    children.push(node.expr);
  } else if (node.kind === 'Return' && node.expr) {
    children.push(node.expr);
  } else if (node.kind === 'Defer') {
    children.push(node.statement);
  } else if (node.kind === 'If') {
    children.push(node.condition, node.thenBranch);
    if (node.elseBranch) children.push(node.elseBranch);
  } else if (node.kind === 'While') {
    children.push(node.condition, node.body);
  } else if (node.kind === 'For') {
    if (node.init) children.push(node.init);
    if (node.condition) children.push(node.condition);
    if (node.update) children.push(node.update);
    children.push(node.body);
  } else if (node.kind === 'ForIn') {
    children.push(node.iterable);
    if (node.rangeEnd) children.push(node.rangeEnd);
    children.push(node.body);
  } else if (node.kind === 'Switch') {
    children.push(node.discriminant);
    for (const c of node.cases) children.push(...c.statements);
  } else if (node.kind === 'Call') {
    children.push(...node.args);
  } else if (node.kind === 'ArrayLiteral') {
    children.push(...node.elements);
  } else if (node.kind === 'IndexExpr') {
    children.push(node.object, node.index);
  } else if (node.kind === 'StructLiteral') {
    for (const f of node.fields) children.push(f.value);
  } else if (node.kind === 'MemberExpr') {
    children.push(node.object);
  } else if (node.kind === 'BinaryOp') {
    children.push(node.left, node.right);
  } else if (node.kind === 'UnaryOp') {
    children.push(node.operand);
  }

  return (
    <div>
      <div
        className="py-0.5 text-xs font-mono leading-relaxed hover:bg-slate-800/60 rounded px-1"
        style={{ paddingLeft: `${indent + 6}px` }}
      >
        {depth > 0 && <span className="text-slate-600 mr-1.5">├─</span>}
        {renderLabel()}
      </div>
      {children.map((child, idx) => (
        <AstInspector key={idx} node={child} depth={depth + 1} />
      ))}
    </div>
  );
}
