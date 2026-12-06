import { useEffect, useRef, useState } from 'react';
import { animate, stagger } from 'animejs';
import wordmarkUrl from '../assets/wordmark.svg';
import { initGlassPointer, refract, supportsRefraction } from '../lib/glass';
import { LINKS } from '../lib/links';
import { GitHubIcon, HeartIcon } from './Icons';

type Page = 'home' | 'download' | 'notfound';

const SECTIONS = [
    { href: '/#features', label: 'Features' },
    { href: '/#scripting', label: 'Scripting' },
    { href: '/#platforms', label: 'Platforms' },
    { href: '/#agents', label: 'AI agents' },
];

export function Nav({ page }: { page: Page }) {
    const [open, setOpen] = useState(false);
    const bar = useRef<HTMLDivElement>(null);
    const sheet = useRef<HTMLDivElement>(null);

    useEffect(() => {
        const stopPointer = initGlassPointer();
        const stopRefract = bar.current && supportsRefraction() ? refract(bar.current, { radius: 32, bezel: 16, strength: 38 }) : null;
        return () => {
            stopPointer();
            stopRefract?.();
        };
    }, []);

    useEffect(() => {
        if (!open) return;
        const el = sheet.current;
        if (el && !window.matchMedia('(prefers-reduced-motion: reduce)').matches) {
            animate(el, { opacity: [0, 1], y: [-10, 0], scale: [0.98, 1], duration: 450, ease: 'out(4)' });
            animate(el.querySelectorAll('a'), { opacity: [0, 1], y: [8, 0], delay: stagger(35, { start: 80 }), duration: 420, ease: 'out(3)' });
        }
        const onKey = (e: KeyboardEvent) => {
            if (e.key === 'Escape') setOpen(false);
        };
        document.addEventListener('keydown', onKey);
        return () => document.removeEventListener('keydown', onKey);
    }, [open]);

    return (
        <header className="nav" data-intro>
            <div className="wrap">
                <div className="nav__bar glass" ref={bar}>
                    <a className="nav__brand" href="/" aria-label="JasperEngine home">
                        <img className="nav__wordmark" src={wordmarkUrl} alt="" width="208" height="40" />
                    </a>
                    <nav className="nav__links" aria-label="Sections">
                        {SECTIONS.map((s) => (
                            <a className="nav__link" href={s.href} key={s.href}>
                                {s.label}
                            </a>
                        ))}
                        <a className="nav__link" href={LINKS.features}>
                            Docs
                        </a>
                    </nav>
                    <a className="nav__icon-link" href={LINKS.github} aria-label="JasperEngine on GitHub">
                        <GitHubIcon />
                    </a>
                    <a className="btn btn--sponsor btn--small nav__sponsor" href={LINKS.sponsor} aria-label="Sponsor JasperEngine on GitHub Sponsors">
                        <HeartIcon className="heart" />
                        <span className="nav__sponsor-label">Sponsor</span>
                    </a>
                    <a
                        className="btn btn--primary btn--small nav__cta"
                        href="/download/"
                        aria-current={page === 'download' ? 'page' : undefined}
                    >
                        Download
                    </a>
                    <button
                        type="button"
                        className="nav__menu-btn"
                        aria-expanded={open}
                        aria-controls="nav-sheet"
                        aria-label={open ? 'Close the menu' : 'Open the menu'}
                        onClick={() => setOpen((o) => !o)}
                    >
                        <span />
                    </button>
                </div>
            </div>
            <div className="nav__sheet glass" id="nav-sheet" ref={sheet} hidden={!open}>
                {SECTIONS.map((s) => (
                    <a href={s.href} key={s.href} onClick={() => setOpen(false)}>
                        {s.label}
                    </a>
                ))}
                <a href={LINKS.features}>Docs</a>
                <a href={LINKS.github}>GitHub</a>
                <a href={LINKS.sponsor} className="nav__sheet-sponsor">
                    <HeartIcon className="heart" /> Sponsor JasperEngine
                </a>
                <a className="btn btn--primary" href="/download/">
                    Download the editor
                </a>
            </div>
        </header>
    );
}

export function Footer() {
    const year = 2026;
    return (
        <footer className="footer">
            <div className="wrap">
                <div className="footer__grid">
                    <div className="footer__brand">
                        <img className="footer__wordmark" src={wordmarkUrl} alt="JasperEngine" width="300" height="58" loading="lazy" />
                        <p>
                            An open-source engine for 2D and 3D games, with a Unity-style editor, Lua and C++ scripting, and
                            export to desktop, mobile and the web.
                        </p>
                    </div>
                    <div className="footer__col">
                        <h2>Product</h2>
                        <ul>
                            <li>
                                <a href="/download/">Download</a>
                            </li>
                            <li>
                                <a href="/#features">Features</a>
                            </li>
                            <li>
                                <a href="/#platforms">Platforms</a>
                            </li>
                            <li>
                                <a href="/#agents">MCP server</a>
                            </li>
                            <li>
                                <a href={LINKS.features}>Feature list</a>
                            </li>
                        </ul>
                    </div>
                    <div className="footer__col">
                        <h2>Docs</h2>
                        <ul>
                            <li>
                                <a href={LINKS.shipping}>Shipping games</a>
                            </li>
                            <li>
                                <a href={LINKS.luaApi}>Lua API</a>
                            </li>
                            <li>
                                <a href={LINKS.cpp}>C++ scripting</a>
                            </li>
                            <li>
                                <a href={LINKS.glossary}>Unity glossary</a>
                            </li>
                            <li>
                                <a href={LINKS.shortcuts}>Keyboard shortcuts</a>
                            </li>
                        </ul>
                    </div>
                    <div className="footer__col">
                        <h2>Community</h2>
                        <ul>
                            <li>
                                <a href={LINKS.github}>GitHub</a>
                            </li>
                            <li>
                                <a href={LINKS.issues}>Issues</a>
                            </li>
                            <li>
                                <a href={LINKS.contributing}>Contributing</a>
                            </li>
                            <li>
                                <a href={LINKS.sponsor} className="footer__sponsor">
                                    <HeartIcon className="heart" /> Sponsor
                                </a>
                            </li>
                            <li>
                                <a href={LINKS.license}>MIT License</a>
                            </li>
                        </ul>
                    </div>
                </div>
                <div className="footer__base">
                    <p>
                        © {year} JasperDev, Eduardo Doria and contributors. Based on{' '}
                        <a href={LINKS.doriax}>Doriax</a>.
                    </p>
                    <p>
                        CI runs on <a href={LINKS.namespace}>Namespace</a>.
                    </p>
                </div>
            </div>
        </footer>
    );
}

export function Backdrop() {
    return (
        <div className="backdrop" aria-hidden="true">
            <div className="backdrop__field backdrop__field--jasper" data-intro />
            <div className="backdrop__field backdrop__field--amber" data-intro />
            <div className="backdrop__field backdrop__field--sky" data-intro />
            <div className="backdrop__field backdrop__field--teal" data-intro />
            <div className="backdrop__grain" />
        </div>
    );
}

export function SkipLink() {
    return (
        <a className="skip-link" href="#main">
            Skip to content
        </a>
    );
}
