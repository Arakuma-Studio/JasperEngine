import { animate, createTimeline, stagger } from 'animejs';
import { useRef } from 'react';
import logoUrl from '../assets/logo.svg';
import { ArrowIcon, GitHubIcon, HeartIcon } from '../components/Icons';
import { LINKS } from '../lib/links';
import { useMotion, whenVisible } from '../lib/motion';

const CARDS = [
    { title: 'Star the repository', text: 'The code, the issues and every nightly build live on GitHub.', href: LINKS.github },
    { title: 'Report a bug', text: 'Open an issue with the steps, the platform and the graphics backend.', href: LINKS.issues },
    { title: 'Send a pull request', text: 'CONTRIBUTING.md and AGENTS.md hold the rules every contributor follows, human or agent.', href: LINKS.contributing },
    { title: 'Read the docs', text: 'Features, shipping, the Lua API, C++ scripting and the MCP server.', href: LINKS.features },
];

export function Community() {
    const root = useRef<HTMLElement>(null);

    useMotion(root, (scope) => {
        const el = root.current;
        if (!el || scope.matches.reduce) return;
        const panel = el.querySelector('.community');
        if (!panel) return;
        createTimeline({ autoplay: whenVisible(panel, '10%'), defaults: { ease: 'out(4)' } })
            .add(panel, { opacity: [0, 1], scale: [0.97, 1], duration: 1200 }, 0)
            .add(panel.querySelector('.community__mascot') ?? [], { y: [60, 0], rotate: [12, 0], opacity: [0, 1], duration: 1400, ease: 'outElastic(1, .75)' }, 200)
            .add(panel.querySelectorAll('[data-reveal]'), { opacity: [0, 1], y: [24, 0], duration: 900, delay: stagger(80) }, 250)
            .add(panel.querySelectorAll('.ccard'), { opacity: [0, 1], y: [30, 0], duration: 900, delay: stagger(80) }, 500);
        animate(panel.querySelector('.community__mascot img') ?? [], { rotate: [-3, 3], duration: 2600, loop: true, alternate: true, ease: 'inOut(2)', delay: 1600 });
    });

    return (
        <section className="section" id="community" ref={root} aria-labelledby="community-title">
            <div className="wrap">
                <div className="community glass">
                    <div className="community__mascot" aria-hidden="true">
                        <img src={logoUrl} alt="" width="120" height="120" loading="lazy" />
                    </div>
                    <div className="community__head">
                        <h2 className="h2" id="community-title" data-reveal>
                            Open source under the MIT license
                        </h2>
                        <p className="lead" data-reveal>
                            JasperEngine is developed in the open, and bug reports and pull requests are welcome. It is
                            based on{' '}
                            <a className="inline-link" href={LINKS.doriax}>
                                Doriax
                            </a>{' '}
                            by Eduardo Doria and contributors.
                        </p>
                        <a className="btn btn--primary" href={LINKS.github} data-reveal>
                            <GitHubIcon /> Open JasperEngine on GitHub
                        </a>
                        <div className="sponsor-card" data-reveal>
                            <p>
                                JasperEngine is free and MIT licensed. Sponsoring through GitHub Sponsors supports
                                Arakuma Studio, the organization that develops it.
                            </p>
                            <a className="btn btn--sponsor btn--small" href={LINKS.sponsor}>
                                <HeartIcon className="heart" /> Sponsor on GitHub
                            </a>
                        </div>
                    </div>
                    <ul className="community__cards">
                        {CARDS.map((c) => (
                            <li key={c.title}>
                                <a className="ccard" href={c.href}>
                                    <span className="ccard__title">
                                        {c.title} <ArrowIcon />
                                    </span>
                                    <span className="ccard__text">{c.text}</span>
                                </a>
                            </li>
                        ))}
                    </ul>
                </div>
            </div>
        </section>
    );
}
