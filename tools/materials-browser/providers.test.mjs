import assert from 'node:assert/strict';
import { after, before, test } from 'node:test';
import { chromium } from 'playwright-core';
import { libgenFile, libgenRecord, isMissingRedirect, readAnnaPage, readZlibraryPage } from './providers.mjs';

const md5 = '8fb9040bf432290c6c7781564f03a453';
let browser;
before(async () => { browser = await chromium.launch({ chromiumSandbox: true }); });
after(async () => { await browser?.close(); });

test('LibGen checks file and edition identity instead of accepting the first result', () => {
  assert.equal(libgenFile([], md5), null);
  assert.throws(() => libgenFile('<html>Unavailable</html>', md5), /invalid/);
  const file = { md5, pages: '288', editions: { 1: { e_id: '2' } } };
  assert.equal(libgenFile({ 1: { md5: 'wrong' }, 2: file }, md5), file);
  const edition = { title: 'A Book', author: 'Family, Given; Another, Author',
    year: '1993', files: { 1: { md5 } }, add: { 1: { name_en: 'Language', value: 'eng' } } };
  const result = libgenRecord(file, { 2: edition }, '2', md5, 'https://metadata.invalid/json.php');
  assert.deepEqual(result.creators, ['Family, Given', 'Another, Author']);
  assert.equal(result.fields.numPages, '288');
  assert.equal(result.fields.language, 'eng');
  assert.throws(() => libgenRecord(file, { 2: { ...edition, files: {} } }, '2', md5, ''), /reference/);
});

async function readFixture(path, html, read) {
  const page = await browser.newPage();
  try {
    await page.route('https://metadata.invalid/**', route => route.fulfill({ contentType: 'text/html', body: html }));
    await page.goto(`https://metadata.invalid${path}`);
    return await page.evaluate(read);
  } finally { await page.close(); }
}

test('Z-Library recognizes a DOI mislabeled ISBN and preserves comma-separated author credit', async () => {
  const result = await readFixture('/book/example', `
    <script type="application/ld+json">{"@type":"Book","description":"An article."}</script>
    <div class="details-book-info-container"><h1 class="book-title">An article</h1>
      <i class="authors"><a>Family</a>, <a>Given</a>, <a>Other</a>, <a>Person</a></i></div>
    <div class="bookProperty property_content_type"><div class="property_value">Articles</div></div>
    <div class="bookProperty property_isbn"><div class="property_value">10.1234/example</div></div>
    <div class="bookProperty property_year"><div class="property_value">1995</div></div>`, readZlibraryPage);
  assert.equal(result.item_type, 'journalArticle');
  assert.deepEqual(result.identifiers, [{ scheme: 'doi', value: '10.1234/example' }]);
  assert.deepEqual(result.creators, ['Family, Given, Other, Person']);
  assert.equal(result.creators_unparsed, true);
  assert.equal(result.fields.date, '1995');
});

test('Anna extracts publication fields and scoped, quoted identifiers, not unrelated page links', async () => {
  const result = await readFixture(`/md5/${md5}`, `
    <div data-content="A Book" class="text-violet-900"></div>
    <div data-content="Family, Given; Other, Person" class="text-amber-900"></div>
    <section><a href="/search?q=Publisher"><span class="icon-[mdi--company]"></span>Publisher, Series, 1993</a>
      <div class="text-gray-800">English [en] &middot; PDF &middot; 5MB &middot; 1993 &middot; Book (non-fiction)</div>
      <div class="js-md5-top-box-description"><div>DESCRIPTION</div><div>A description.</div></div>
      <div class="js-md5-codes-container"><a href='/search?q="isbn13:9780849382727"'>ISBN</a></div>
    </section><a href="/search?q=doi:unrelated">Other content</a>`, readAnnaPage);
  assert.deepEqual(result.fields, { title: 'A Book', publisher: 'Publisher', date: '1993', language: 'en', abstractNote: 'A description.' });
  assert.deepEqual(result.creators, ['Family, Given', 'Other, Person']);
  assert.deepEqual(result.identifiers, [{ scheme: 'isbn', value: '9780849382727' }]);
  assert.equal(isMissingRedirect('anna', `https://metadata.invalid/search?q=%22md5:${md5}%22`, md5), true);
  assert.equal(isMissingRedirect('anna', 'https://metadata.invalid/search?q=unrelated', md5), false);
});
