#!/usr/bin/env node
import { chromium } from 'playwright-core';
import { join } from 'node:path';
import { homedir } from 'node:os';
import { parseArgs } from 'node:util';
import { compact, isMissingRedirect, libgenFile, libgenRecord, readAnnaPage, readZlibraryPage } from './providers.mjs';

const origins = {
  anna: 'https://annas-archive.gl', libgen: 'https://libgen.li', zlibrary: 'https://z-lib.gd',
};
let context;
let cancelled = false;
const cancel = () => {
  cancelled = true;
  void context?.close().catch(() => {});
};

async function lookup() {
  const { values, positionals: hashes } = parseArgs({ allowPositionals: true, options: {
    'revision-ends': { type: 'string' },
    'first-match': { type: 'boolean' },
    providers: { type: 'string', default: 'libgen,zlibrary,anna' },
    'anna-origin': { type: 'string', default: origins.anna },
    'libgen-origin': { type: 'string', default: origins.libgen },
    'zlibrary-origin': { type: 'string', default: origins.zlibrary },
  } });
  if (values['revision-ends']) {
    const { historicalEnds } = await import('./revisions.mjs');
    console.log(JSON.stringify(await historicalEnds(values['revision-ends'])));
    return;
  }
  const providers = [...new Set(values.providers.split(','))];
  if (!hashes.length || hashes.some(hash => !/^[a-f0-9]{32}$/i.test(hash)) ||
      providers.some(provider => !Object.hasOwn(origins, provider)))
    throw new Error('Usage: athena-materials-browser [--providers libgen,zlibrary,anna] MD5 [MD5 ...]');
  for (const provider of providers) {
    const url = new URL(values[`${provider}-origin`]);
    if (!['http:', 'https:'].includes(url.protocol) || url.username || url.password ||
        url.pathname !== '/' || url.search || url.hash)
      throw new Error(`${provider}: expected an HTTP(S) origin without credentials, path or query`);
    origins[provider] = url.origin;
  }
  process.on('SIGINT', cancel);
  process.on('SIGTERM', cancel);
  const profile = process.env.ATHENA_MATERIALS_BROWSER_PROFILE || join(
    process.env.XDG_CACHE_HOME || join(homedir(), '.cache'), 'athena', 'materials-browser');
  context = await chromium.launchPersistentContext(profile, {
    ...(process.env.ATHENA_MATERIALS_CHROME ? { executablePath: process.env.ATHENA_MATERIALS_CHROME } : {}),
    headless: false, chromiumSandbox: true, viewport: null,
    // Wayland supplies KDE's fractional scale; do not multiply it a second time.
    args: process.platform === 'linux' && process.env.WAYLAND_DISPLAY
      ? ['--ozone-platform=wayland', '--force-device-scale-factor=1'] : [],
  });
  context.on('close', () => { cancelled = true; });
  const page = context.pages()[0] || await context.newPage();
  page.on('close', cancel);
  let httpStatus = 0;
  page.on('response', response => {
    if (response.request().isNavigationRequest() && response.frame() === page.mainFrame())
      httpStatus = response.status();
  });
  for (const hash of hashes) {
    const md5 = hash.toLowerCase();
    const results = [];
    for (const provider of providers) {
      if (cancelled) break;
      const deadline = Date.now() + 300000;
      let announced = false;
      const read = async (url, extract) => {
        httpStatus = 0;
        await page.goto(url, { waitUntil: 'domcontentloaded', timeout: 30000 });
        while (!cancelled && Date.now() < deadline) {
          let state;
          try {
            state = await page.evaluate(() => ({ title: document.title,
              text: document.body?.innerText || '',
              login: [...document.querySelectorAll('input[type="password"]')]
                .some(input => input.getClientRects().length > 0),
            }));
            const challenge = /ddos.guard|checking your browser|just a moment|security verification/i.test(state.title) ||
              /Checking your browser before accessing|Complete the manual check/i.test(state.text);
            if (!challenge && !state.login) {
              if (httpStatus === 404) return null;
              if (httpStatus >= 400) throw new Error(`HTTP ${httpStatus}: ${state.text.slice(0,240)}`);
              const result = await extract(state);
              if (result !== undefined) return result;
              throw new Error(`Unrecognized metadata page: ${state.title || state.text.slice(0,160)}`);
            }
            if (!announced) {
              announced = true;
              await page.bringToFront();
              console.error(JSON.stringify({ status: 'needs-user', provider, md5, url,
                message: 'Complete any browser check or sign-in in this window. Lookup resumes automatically. Close it to cancel.' }));
            }
          } catch (error) {
            if (!error.message.includes('Execution context was destroyed')) throw error;
          }
          await page.waitForTimeout(500);
        }
        throw new Error(cancelled ? 'Browser lookup cancelled' : 'Browser verification timed out after five minutes');
      };
      const json = url => read(url, state => JSON.parse(state.text));
      try {
        let record;
        if (provider === 'libgen') {
          const url = new URL('/json.php', origins.libgen);
          url.search = new URLSearchParams({ object: 'f', md5, addkeys: '*' });
          const payload = await json(url.href);
          const file = payload === null ? null : libgenFile(payload, md5);
          if (file) {
            const ids = [...new Set(Object.values(file.editions || {}).map(e => e.e_id).filter(Boolean))];
            if (ids.length !== 1) throw new Error(`LibGen file has ${ids.length} editions; cannot select a unique edition`);
            url.search = new URLSearchParams({ object: 'e', ids: ids[0], addkeys: '*' });
            const edition = await json(url.href);
            record = libgenRecord(file, edition, ids[0], md5, url.href);
            const seriesId = edition[ids[0]].issue_s_id;
            if (record.item_type === 'journalArticle' && seriesId && seriesId !== '0') {
              url.search = new URLSearchParams({ object: 's', ids: seriesId, addkeys: '*' });
              try {
                const series = (await json(url.href))?.[seriesId];
                if (!series?.title) throw new Error('LibGen returned no journal record');
                record.fields.publicationTitle = series.title;
                if (!record.fields.publisher && series.publisher) record.fields.publisher = series.publisher;
              } catch (error) {
                if (cancelled) throw error;
                record.warnings = [`Journal metadata: ${error.message}`];
              }
            }
          }
        } else {
          const url = `${origins[provider]}/md5/${md5}`;
          const extract = provider === 'anna' ? readAnnaPage : readZlibraryPage;
          record = await read(url, async state => {
            if (isMissingRedirect(provider, page.url(), md5)) return null;
            if (provider === 'anna' && new URL(page.url()).pathname !== `/md5/${md5}`)
              throw new Error('Anna lookup navigated away from the requested MD5');
            const data = await page.evaluate(extract);
            if (data) return data;
            if (/not found|nothing found|book was not found/i.test(state.title) ||
                /The file you are looking for is not available|On your request nothing has been found/i.test(state.text)) return null;
            return undefined;
          });
          if (record) Object.assign(record, { status: 'found',
            provider: provider === 'anna' ? 'annas-archive' : provider,
            md5, source: page.url(), fields: compact(record.fields) });
        }
        results.push(record || { status: 'not-found', provider: provider === 'anna' ? 'annas-archive' : provider, md5 });
        if (record) break;
      } catch (error) {
        results.push({ status: cancelled ? 'cancelled' : 'error',
          provider: provider === 'anna' ? 'annas-archive' : provider, md5,
          message: cancelled ? 'Browser lookup cancelled' : error.message });
      }
    }
    console.log(JSON.stringify({ md5, status: cancelled ? 'cancelled' :
      results.some(result => result.status === 'found') ? 'found' :
      results.some(result => result.status === 'error') ? 'error' : 'not-found', results }));
    if (cancelled || (values['first-match'] && results.some(result => result.status === 'found'))) break;
  }
}

try {
  await lookup();
} catch (error) {
  console.error(error.message);
  process.exitCode = 1;
} finally {
  process.off('SIGINT', cancel);
  process.off('SIGTERM', cancel);
  await context?.close();
}
