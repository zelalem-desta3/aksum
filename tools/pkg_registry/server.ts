import express, { type NextFunction, type Request, type Response } from 'express';
import crypto from 'node:crypto';
import fs from 'node:fs';
import path from 'node:path';

const SPKI_ED25519_PREFIX = Buffer.from('302a300506032b6570032100', 'hex');
const SAFE_NAME_RE = /^[a-zA-Z0-9_-]{1,64}$/;
const SAFE_VER_RE = /^[0-9a-zA-Z._-]{1,32}$/;

interface RegistryVersionRecord {
  name: string;
  version: string;
  sha256: string;
  keyId: string;
  fingerprint: string;
  alg: string;
  description: string;
  license: string;
  publishedAt: string;
  yanked: boolean;
  sizeBytes: number;
}

interface RegistryIndex {
  packages: Record<string, Record<string, RegistryVersionRecord>>;
}

function parseKeyValText(text: string): Record<string, string> {
  const map: Record<string, string> = {};
  for (const rawLine of text.split(/\r?\n/)) {
    const idx = rawLine.indexOf('=');
    if (idx <= 0) continue;
    const k = rawLine.slice(0, idx).trim();
    const v = rawLine.slice(idx + 1).trim();
    map[k] = v;
  }
  return map;
}

function verifyEd25519Signature(sha256Hex: string, sigText: string, pubText: string): {
  ok: boolean;
  error?: string;
  keyId: string;
  fingerprint: string;
  alg: string;
} {
  const sigMap = parseKeyValText(sigText);
  const pubMap = parseKeyValText(pubText);
  const alg = sigMap.alg || '';
  const keyId = sigMap.key_id || '';
  const fp = sigMap.fingerprint || '';
  const pubHex = sigMap.pub_hex || pubMap.pub_hex || '';
  const sigHex = sigMap.sig_hex || '';

  if (alg !== 'ed25519') {
    return { ok: false, error: 'Registry requires Ed25519 signatures', keyId, fingerprint: fp, alg };
  }
  if (!keyId || !/^[0-9a-f]{64}$/i.test(fp) || !/^[0-9a-f]{64}$/i.test(pubHex) || !/^[0-9a-f]{128}$/i.test(sigHex)) {
    return { ok: false, error: 'Malformed Ed25519 signature or public key payload', keyId, fingerprint: fp, alg };
  }
  if (sigMap.sha256?.toLowerCase() !== sha256Hex.toLowerCase()) {
    return { ok: false, error: 'Signature digest disagrees with package archive SHA-256', keyId, fingerprint: fp, alg };
  }
  const pubRaw = Buffer.from(pubHex, 'hex');
  const calcFp = crypto.createHash('sha256').update(pubRaw).digest('hex');
  if (calcFp.toLowerCase() !== fp.toLowerCase()) {
    return { ok: false, error: 'Public key fingerprint mismatch', keyId, fingerprint: fp, alg };
  }
  const keyObj = crypto.createPublicKey({
    key: Buffer.concat([SPKI_ED25519_PREFIX, pubRaw]),
    format: 'der',
    type: 'spki',
  });
  const sigRaw = Buffer.from(sigHex, 'hex');
  const valid = crypto.verify(null, Buffer.from(sha256Hex, 'utf8'), keyObj, sigRaw);
  if (!valid) {
    return { ok: false, error: 'Invalid Ed25519 cryptographic signature', keyId, fingerprint: fp, alg };
  }
  return { ok: true, keyId, fingerprint: fp, alg };
}

export function createRegistryApp(dataDir: string, authToken = '') {
  fs.mkdirSync(dataDir, { recursive: true });
  const indexPath = path.join(dataDir, 'index.json');

  const loadIndex = (): RegistryIndex => {
    const empty: RegistryIndex = { packages: Object.create(null) as Record<string, Record<string, RegistryVersionRecord>> };
    if (!fs.existsSync(indexPath)) return empty;
    try {
      const parsed = JSON.parse(fs.readFileSync(indexPath, 'utf8')) as Partial<RegistryIndex>;
      if (!parsed || typeof parsed.packages !== 'object' || parsed.packages === null) return empty;
      for (const [k, v] of Object.entries(parsed.packages)) {
        if (!SAFE_NAME_RE.test(k) || k === '__proto__' || k === 'constructor' || k === 'prototype') continue;
        if (v && typeof v === 'object') empty.packages[k] = v;
      }
      return empty;
    } catch {
      return empty;
    }
  };

  const saveIndex = (idx: RegistryIndex) => {
    const tmp = `${indexPath}.tmp.${process.pid}`;
    fs.writeFileSync(tmp, JSON.stringify(idx, null, 2), 'utf8');
    fs.renameSync(tmp, indexPath);
  };

  const pkgVerDir = (name: string, version: string): string => {
    if (!SAFE_NAME_RE.test(name) || !SAFE_VER_RE.test(version) ||
        name === '__proto__' || name === 'constructor' || name === 'prototype') {
      throw new Error('Invalid package name or version');
    }
    const base = path.resolve(dataDir, 'packages');
    const resolved = path.resolve(base, name, version);
    if (!resolved.startsWith(base + path.sep)) {
      throw new Error('Resolved path escapes registry storage');
    }
    if (fs.existsSync(resolved)) {
      const st = fs.lstatSync(resolved);
      if (st.isSymbolicLink() || !st.isDirectory()) {
        throw new Error('Invalid package directory entry');
      }
    }
    return resolved;
  };

  const requireAuth = (req: Request, res: Response, next: NextFunction) => {
    if (!authToken) {
      next();
      return;
    }
    const header = req.header('authorization') || '';
    const token = header.startsWith('Bearer ') ? header.slice(7).trim() : '';
    const tokenBuf = Buffer.from(token, 'utf8');
    const authBuf = Buffer.from(authToken, 'utf8');
    if (!token || tokenBuf.length !== authBuf.length ||
        !crypto.timingSafeEqual(tokenBuf, authBuf)) {
      res.status(401).json({ ok: false, error: 'Unauthorized registry token' });
      return;
    }
    next();
  };

  const app = express();
  app.use((_req, res, next) => {
    res.setHeader('X-Content-Type-Options', 'nosniff');
    res.setHeader('Cache-Control', 'no-store');
    next();
  });
  app.use(express.json({ limit: '16mb' }));

  app.get('/health', (_req, res) => {
    res.json({ ok: true, service: 'aksum-pkg-registry', version: '3.0.1' });
  });

  app.get('/api/v1/packages', (req, res) => {
    const q = String(req.query.q ?? '').trim().toLowerCase();
    const includeYanked = req.query.includeYanked === '1' || req.query.includeYanked === 'true';
    const idx = loadIndex();
    const list: RegistryVersionRecord[] = [];
    for (const [name, versions] of Object.entries(idx.packages)) {
      for (const rec of Object.values(versions)) {
        if (rec.yanked && !includeYanked) continue;
        if (!q || name.toLowerCase().includes(q) || rec.description.toLowerCase().includes(q)) {
          list.push(rec);
        }
      }
    }
    list.sort((a, b) => a.name.localeCompare(b.name) || b.version.localeCompare(a.version));
    res.json({ ok: true, count: list.length, packages: list });
  });

  app.get('/api/v1/packages/:name', (req, res) => {
    const name = req.params.name || '';
    if (!SAFE_NAME_RE.test(name)) {
      res.status(400).json({ ok: false, error: 'Invalid package name' });
      return;
    }
    const idx = loadIndex();
    const versions = idx.packages[name];
    if (!versions) {
      res.status(404).json({ ok: false, error: `Package '${name}' not found` });
      return;
    }
    res.json({ ok: true, name, versions: Object.values(versions) });
  });

  app.get('/api/v1/packages/:name/:version/download', (req, res) => {
    try {
      const name = String(req.params.name ?? '');
      const version = String(req.params.version ?? '');
      const dir = pkgVerDir(name, version);
      const idx = loadIndex();
      let isYanked = Boolean(idx.packages[name]?.[version]?.yanked);
      const metaPath = path.join(dir, 'metadata.json');
      if (!isYanked && fs.existsSync(metaPath)) {
        try {
          const meta = JSON.parse(fs.readFileSync(metaPath, 'utf8')) as Partial<RegistryVersionRecord>;
          if (meta.yanked) isYanked = true;
        } catch {
          // ignore corrupt metadata fallback
        }
      }
      if (isYanked) {
        res.status(410).json({ ok: false, error: 'Package version has been yanked' });
        return;
      }
      const akpkg = path.join(dir, 'package.akpkg');
      if (!fs.existsSync(akpkg)) {
        res.status(404).json({ ok: false, error: 'Package archive not found' });
        return;
      }
      const bytes = fs.readFileSync(akpkg);
      const sha = crypto.createHash('sha256').update(bytes).digest('hex');
      res.setHeader('Content-Type', 'application/octet-stream');
      res.setHeader('X-Aksum-Sha256', sha);
      res.send(bytes);
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: (err as Error).message });
    }
  });

  app.get('/api/v1/packages/:name/:version/sig', (req, res) => {
    try {
      const dir = pkgVerDir(String(req.params.name ?? ''), String(req.params.version ?? ''));
      const sigFile = path.join(dir, 'package.akpkg.sig');
      if (!fs.existsSync(sigFile)) {
        res.status(404).json({ ok: false, error: 'Signature not found' });
        return;
      }
      res.type('text/plain').send(fs.readFileSync(sigFile, 'utf8'));
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: (err as Error).message });
    }
  });

  app.get('/api/v1/packages/:name/:version/pub', (req, res) => {
    try {
      const dir = pkgVerDir(String(req.params.name ?? ''), String(req.params.version ?? ''));
      const pubFile = path.join(dir, 'publisher.pub');
      if (!fs.existsSync(pubFile)) {
        res.status(404).json({ ok: false, error: 'Publisher key not found' });
        return;
      }
      res.type('text/plain').send(fs.readFileSync(pubFile, 'utf8'));
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: (err as Error).message });
    }
  });

  app.post('/api/v1/packages/publish', requireAuth, (req, res) => {
    try {
      const { name, version, description = '', license = 'MIT', sha256, archiveBase64, sigText, pubText } =
        req.body as {
          name?: string;
          version?: string;
          description?: string;
          license?: string;
          sha256?: string;
          archiveBase64?: string;
          sigText?: string;
          pubText?: string;
        };
      if (typeof name !== 'string' || typeof version !== 'string' ||
          typeof archiveBase64 !== 'string' || typeof sigText !== 'string' || typeof pubText !== 'string' ||
          !name || !version || !archiveBase64 || !sigText || !pubText ||
          (sha256 !== undefined && typeof sha256 !== 'string')) {
        res.status(400).json({ ok: false, error: 'Missing or invalid publish fields (name, version, archiveBase64, sigText, pubText)' });
        return;
      }
      const dir = pkgVerDir(name, version);
      const idx = loadIndex();
      if (idx.packages[name]?.[version] || fs.existsSync(path.join(dir, 'package.akpkg'))) {
        res.status(409).json({ ok: false, error: `Package ${name}@${version} already exists (published versions are immutable)` });
        return;
      }

      const cleanB64 = archiveBase64.replace(/\s+/g, '');
      if (cleanB64.length === 0 || cleanB64.length % 4 !== 0 || !/^[A-Za-z0-9+/]+={0,2}$/.test(cleanB64)) {
        res.status(400).json({ ok: false, error: 'Malformed base64 archive payload' });
        return;
      }
      const archiveBytes = Buffer.from(cleanB64, 'base64');
      if (archiveBytes.length < 512) {
        res.status(400).json({ ok: false, error: 'Invalid archive payload' });
        return;
      }
      const actualSha = crypto.createHash('sha256').update(archiveBytes).digest('hex');
      if (sha256 && sha256.toLowerCase() !== actualSha.toLowerCase()) {
        res.status(400).json({ ok: false, error: 'Archive SHA-256 mismatch' });
        return;
      }

      const sigCheck = verifyEd25519Signature(actualSha, sigText, pubText);
      if (!sigCheck.ok) {
        res.status(400).json({ ok: false, error: sigCheck.error });
        return;
      }

      const existingVersions = idx.packages[name] ? Object.values(idx.packages[name]) : [];
      if (existingVersions.length > 0) {
        const ownerFp = existingVersions[0].fingerprint;
        if (ownerFp && sigCheck.fingerprint.toLowerCase() !== ownerFp.toLowerCase()) {
          res.status(403).json({
            ok: false,
            error: `Publisher key fingerprint mismatch for '${name}' (TOFU owner continuity enforced)`,
          });
          return;
        }
      }

      fs.mkdirSync(dir, { recursive: true });
      fs.writeFileSync(path.join(dir, 'package.akpkg'), archiveBytes);
      fs.writeFileSync(path.join(dir, 'package.akpkg.sig'), sigText, 'utf8');
      fs.writeFileSync(path.join(dir, 'publisher.pub'), pubText, 'utf8');

      const record: RegistryVersionRecord = {
        name,
        version,
        sha256: actualSha,
        keyId: sigCheck.keyId,
        fingerprint: sigCheck.fingerprint,
        alg: sigCheck.alg,
        description: String(description).slice(0, 256),
        license: String(license).slice(0, 64),
        publishedAt: new Date().toISOString(),
        yanked: false,
        sizeBytes: archiveBytes.length,
      };
      fs.writeFileSync(path.join(dir, 'metadata.json'), JSON.stringify(record, null, 2), 'utf8');

      idx.packages[name] = idx.packages[name] ?? {};
      idx.packages[name][version] = record;
      saveIndex(idx);

      res.status(201).json({ ok: true, package: record });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: (err as Error).message });
    }
  });

  app.post('/api/v1/packages/:name/:version/yank', requireAuth, (req, res) => {
    try {
      const name = String(req.params.name ?? '');
      const version = String(req.params.version ?? '');
      const dir = pkgVerDir(name, version);
      const idx = loadIndex();
      const rec = idx.packages[name]?.[version];
      if (!rec) {
        res.status(404).json({ ok: false, error: 'Package version not found' });
        return;
      }
      rec.yanked = Boolean((req.body as { yanked?: boolean })?.yanked ?? true);
      saveIndex(idx);
      fs.writeFileSync(path.join(dir, 'metadata.json'), JSON.stringify(rec, null, 2), 'utf8');
      res.json({ ok: true, package: rec });
    } catch (err: unknown) {
      res.status(400).json({ ok: false, error: (err as Error).message });
    }
  });

  return app;
}

if (import.meta.url === `file://${process.argv[1]}`) {
  const port = Number(process.env.AKSUM_REGISTRY_PORT || 4873);
  const dataDir = path.resolve(process.env.AKSUM_REGISTRY_DIR || '.aksum_registry_data');
  const token = process.env.AKSUM_REGISTRY_TOKEN || '';
  const app = createRegistryApp(dataDir, token);
  app.listen(port, '0.0.0.0', () => {
    console.log(`AKSUM Package Registry listening on http://0.0.0.0:${port} (dir=${dataDir})`);
  });
}
