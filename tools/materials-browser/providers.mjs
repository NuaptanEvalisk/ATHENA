// Provider-specific schema adapters. Browser transport lives in lookup.mjs.
export function libgenFile(payload, md5) {
  if (Array.isArray(payload) && payload.length === 0) return null;
  if (!payload || Array.isArray(payload) || typeof payload !== 'object')
    throw new Error('LibGen returned an invalid file-record map');
  const entries = Object.values(payload);
  if (!entries.length) return null;
  const matches = entries.filter(file => file?.md5?.toLowerCase() === md5);
  if (matches.length !== 1) throw new Error('LibGen response does not uniquely match the requested MD5');
  return matches[0];
}

export function libgenRecord(file, payload, editionId, md5, source) {
  const edition = payload?.[editionId];
  if (!edition?.title || !Object.values(edition.files || {}).some(f => f.md5?.toLowerCase() === md5))
    throw new Error('LibGen edition is missing or does not reference the requested file');
  const additions = Object.values(edition.add || {});
  const values = name => additions.filter(a => a.name_en === name).map(a => a.value).filter(Boolean);
  const article = file.scimag_id !== '0' && !!file.scimag_id;
  const fields = {
    title: edition.title, publisher: edition.publisher, date: edition.year,
    edition: edition.edition, place: edition.city, language: values('Language')[0],
    abstractNote: values('Description')[0],
  };
  if (article) {
    fields.publicationTitle = edition.series_name;
    fields.volume = edition.issue_volume;
    fields.issue = edition.issue_number;
    fields.pages = edition.issue_first_page
      ? [edition.issue_first_page, edition.issue_last_page].filter(Boolean).join('-') : edition.pages;
  } else {
    fields.subtitle = edition.subtitle;
    fields.series = edition.series_name;
    fields.numPages = edition.pages || file.pages;
  }
  return {
    status: 'found', provider: 'libgen', md5, source, scope: 'file',
    item_type: article ? 'journalArticle' : 'book', fields: compact(fields),
    creators: authors(edition.author),
    identifiers: [
      ...values('ISBN').map(value => ({ scheme: 'isbn', value })),
      ...[edition.doi, ...values('DOI')].filter(Boolean).map(value => ({ scheme: 'doi', value })),
    ],
  };
}

export function authors(value) {
  return String(value || '').split(';').map(name => name.trim()).filter(Boolean);
}

export function compact(fields) {
  return Object.fromEntries(Object.entries(fields)
    .filter(([, value]) => value !== undefined && value !== null && String(value).trim())
    .map(([key, value]) => [key, String(value).trim()]));
}

// These functions execute in the page; use the site's DOM and JSON-LD, not
// layout-dependent text offsets or inferred title-page positions.
export function readZlibraryPage() {
  const heading = document.querySelector('h1.book-title');
  if (!heading || !location.pathname.startsWith('/book/')) return null;
  let book;
  for (const script of document.querySelectorAll('script[type="application/ld+json"]')) {
    const data = JSON.parse(script.textContent);
    const nodes = Array.isArray(data) ? data : data['@graph'] || [data];
    book = nodes.find(node => ['Book', 'ScholarlyArticle'].includes(node['@type'])) || book;
  }
  const property = name => document.querySelector(`.property_${name} .property_value`)?.textContent.trim() || '';
  const article = book?.['@type'] === 'ScholarlyArticle' || /articles/i.test(property('content_type'));
  const fields = {
    title: heading.textContent.trim(), publisher: property('publisher'),
    date: property('year'), edition: property('edition'), language: property('language'),
    series: property('series'), subtitle: property('subtitle'), abstractNote: book?.description || '',
    [article ? 'pages' : 'numPages']: property('pages'),
  };
  const identifiers = [...document.querySelectorAll('.bookProperty.property_isbn .property_value')]
    .map(e => {
      const value = e.textContent.trim();
      return { scheme: /^10\.\d{4,9}\//.test(value) ? 'doi' : 'isbn', value };
    });
  if (book?.isbn && !identifiers.some(id => id.value === book.isbn))
    identifiers.push({ scheme: 'isbn', value: String(book.isbn) });
  const doi = property('doi');
  if (doi) identifiers.push({ scheme: 'doi', value: doi });
  // Z-Library also splits "Family, Given" into separate author links. Preserve
  // its whole credit instead of inventing people from each comma-separated link.
  const credit = document.querySelector('.details-book-info-container .authors')?.textContent.trim() || '';
  return { scope: 'file', item_type: article ? 'journalArticle' : 'book', fields,
    creators: credit ? [credit] : [], creators_unparsed: true, identifiers };
}

export function isMissingRedirect(provider, currentUrl, md5) {
  const url = new URL(currentUrl);
  if (provider === 'anna')
    return url.pathname === '/search' && url.searchParams.get('q') === `"md5:${md5}"`;
  return provider === 'zlibrary' && decodeURIComponent(url.pathname) === `/s/${md5}`;
}

export function readAnnaPage() {
  const title = document.querySelector('[data-content].text-violet-900')?.getAttribute('data-content');
  const description = document.querySelector('.js-md5-top-box-description');
  if (!title || !description) return null;
  const container = description.parentElement;
  const publisherLink = container.querySelector('[class~="icon-[mdi--company]"]')?.closest('a');
  const publisher = publisherLink ? new URL(publisherLink.href).searchParams.get('q') : '';
  const summary = container.querySelector('.text-gray-800')?.textContent || '';
  const parts = summary.split('\u00b7').map(part => part.trim());
  const date = parts.find(part => /^\d{4}$/.test(part)) || '';
  const language = /\[([^\]]+)\]/.exec(parts[0])?.[1] || '';
  const freeform = [...description.children];
  const descriptionLabel = freeform.find(e => e.textContent.trim().toLowerCase() === 'description');
  const identifiers = [...container.querySelectorAll('.js-md5-codes-container a[href]')].flatMap(a => {
    const url = new URL(a.href, location.href);
    const raw = url.searchParams.get('q') || '';
    const query = raw.startsWith('"') && raw.endsWith('"') ? raw.slice(1, -1) : raw;
    const match = /^(doi|isbn13|isbn10):(.+)$/.exec(query);
    return match ? [{ scheme: match[1].startsWith('isbn') ? 'isbn' : 'doi', value: match[2] }] : [];
  });
  return {
    scope: 'aggregate',
    item_type: /Journal article/.test(summary) ? 'journalArticle' : /Book \(/.test(summary) ? 'book' : 'document',
    fields: { title, publisher, date, language,
      abstractNote: descriptionLabel?.nextElementSibling?.textContent.trim() || '' },
    creators: (document.querySelector('[data-content].text-amber-900')?.getAttribute('data-content') || '')
      .split(';').map(name => name.trim()).filter(Boolean),
    identifiers,
  };
}
