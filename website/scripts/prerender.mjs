// Renders each page's React tree into its built HTML, so the pages read complete without
// JavaScript (search engines, link previews, slow phones) and the client only hydrates them.
import { readFile, rm, writeFile } from 'node:fs/promises';

const root = new URL('../', import.meta.url);
const ssrDir = new URL('.ssr/', root);
const { render } = await import(new URL('ssr.js', ssrDir).href);

const pages = [
    ['home', 'dist/index.html'],
    ['download', 'dist/download/index.html'],
    ['notfound', 'dist/404.html'],
];

for (const [page, file] of pages) {
    const path = new URL(file, root);
    const html = await readFile(path, 'utf8');
    if (!html.includes('<!--app-->')) throw new Error(`${file} has no <!--app--> placeholder`);
    await writeFile(path, html.replace('<!--app-->', render(page)));
    console.log(`prerendered ${file}`);
}

await rm(ssrDir, { recursive: true, force: true });
