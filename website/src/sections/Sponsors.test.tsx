import { renderToString } from 'react-dom/server';
import type { ReactNode } from 'react';
import { describe, expect, it } from 'vitest';
import { I18nContext } from '../i18n';
import { en } from '../i18n/en';
import { SPONSORS, type Sponsor } from '../lib/sponsors';
import { Sponsors } from './Sponsors';

const sponsor = (i: number): Sponsor => ({
    name: `Sponsor ${i}`,
    gives: { en: 'support', es: 'apoyo' },
    href: `https://example.com/${i}`,
    logo: `/logo-${i}.svg`,
    width: 300,
    height: 80,
});
const list = (n: number) => Array.from({ length: n }, (_, i) => sponsor(i));
const count = (html: string, needle: string) => html.split(needle).length - 1;
const render = (node: ReactNode) => renderToString(<I18nContext value={{ lang: 'en', t: en }}>{node}</I18nContext>);

describe('Sponsors', () => {
    it('shows four sponsors once each, still', () => {
        const html = render(<Sponsors list={list(4)} />);
        expect(count(html, '<img')).toBe(4);
    });

    it('turns five sponsors into a marquee whose copies are hidden from assistive tech', () => {
        const html = render(<Sponsors list={list(5)} />);
        expect(count(html, '<img')).toBeGreaterThan(5);
        // Each sponsor is reachable exactly once: the other copies are aria-hidden and out of the tab order.
        expect(count(html, 'tabindex="-1"')).toBe(count(html, '<img') - 5);
    });

    it('renders the real list, Namespace today, as a still row', () => {
        const html = render(<Sponsors />);
        expect(count(html, '<img')).toBe(SPONSORS.length);
        expect(html).toContain('namespace.so/github-actions/?utm_source=oss&amp;utm_campaign=jasperengine');
    });
});
