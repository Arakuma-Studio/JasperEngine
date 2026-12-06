import { StrictMode } from 'react';
import { renderToString } from 'react-dom/server';
import { DownloadPage } from '../pages/Download';
import { HomePage } from '../pages/Home';
import { NotFoundPage } from '../pages/NotFound';

const PAGES = { home: HomePage, download: DownloadPage, notfound: NotFoundPage };

/** Used by scripts/prerender.mjs at build time only. */
export function render(page: keyof typeof PAGES): string {
    const Page = PAGES[page];
    return renderToString(
        <StrictMode>
            <Page />
        </StrictMode>,
    );
}
