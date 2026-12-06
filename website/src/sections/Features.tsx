import { animate, createTimeline, stagger } from 'animejs';
import { useRef } from 'react';
import animatorUrl from '../assets/screens/animator.webp';
import codeEditorUrl from '../assets/screens/code-editor.webp';
import htmlUiUrl from '../assets/screens/html-ui.webp';
import lights2dUrl from '../assets/screens/lights-2d.webp';
import titleDesignerUrl from '../assets/screens/title-designer.webp';
import { ArrowIcon } from '../components/Icons';
import { LINKS } from '../lib/links';
import { scrub, useMotion, whenVisible } from '../lib/motion';

interface Card {
    key: string;
    title: string;
    text: string;
    img: string;
    w: number;
    h: number;
    alt: string;
    link: { href: string; label: string };
}

const CARDS: Card[] = [
    {
        key: 'animator',
        title: 'Animate characters with state machines',
        text: 'Animator Controllers with states, blend trees and layers, on any humanoid, with retargeting and Avatar Masks.',
        img: animatorUrl,
        w: 960,
        h: 593,
        alt: "A humanoid running in the Scene view above the Animator window's state graph",
        link: { href: LINKS.animator, label: 'Read the Animator guide' },
    },
    {
        key: 'titles',
        title: 'Design titles in metal and light',
        text: 'The Title Designer adds bevels, glows and lens flares, and bakes them to textures.',
        img: titleDesignerUrl,
        w: 960,
        h: 593,
        alt: 'The Title Designer window with a chrome title and a lens flare',
        link: { href: LINKS.titleDesigner, label: 'Read the Title Designer guide' },
    },
    {
        key: 'lights',
        title: 'Light 2D scenes with normal maps',
        text: 'Sprites, tilemaps and 2D lights with shadow casters: each brick catches the light from its side.',
        img: lights2dUrl,
        w: 1092,
        h: 320,
        alt: 'Three coloured 2D lights on a normal-mapped brick wall',
        link: { href: LINKS.sprites, label: 'Read the sprites guide' },
    },
    {
        key: 'htmlui',
        title: 'Write game UI in HTML and CSS',
        text: 'Flexbox, grid and Lua, drawn by the engine itself, from menus to HUDs.',
        img: htmlUiUrl,
        w: 960,
        h: 593,
        alt: "A game's main menu written in HTML and CSS",
        link: { href: LINKS.htmlUi, label: 'Read the HTML UI guide' },
    },
    {
        key: 'code',
        title: 'Edit scripts in the built-in code editor',
        text: 'Here, the Lua script behind that menu. Files changed outside the editor reload on their own.',
        img: codeEditorUrl,
        w: 960,
        h: 593,
        alt: 'The built-in code editor with the Lua script behind that menu',
        link: { href: LINKS.luaApi, label: 'Read the Lua API' },
    },
];

export function Features() {
    const root = useRef<HTMLElement>(null);

    useMotion(root, (scope) => {
        const el = root.current;
        if (!el || scope.matches.reduce) return;

        const head = el.querySelector('.section-head');
        if (head) {
            animate(head.querySelectorAll('[data-reveal]'), {
                opacity: [0, 1],
                y: [28, 0],
                duration: 1000,
                delay: stagger(90),
                ease: 'out(4)',
                autoplay: whenVisible(head),
            });
        }

        // Each picture opens out of a smaller window as its card arrives, then drifts against the
        // scroll inside its frame.
        el.querySelectorAll<HTMLElement>('.card').forEach((card) => {
            const media = card.querySelector('.card__media');
            const img = card.querySelector('.card__media img');
            const body = card.querySelectorAll('.card__body > *');
            createTimeline({ autoplay: whenVisible(card, '8%'), defaults: { ease: 'out(4)' } })
                .add(card, { opacity: [0, 1], y: [48, 0], duration: 1100 }, 0)
                .add(media ?? [], { clipPath: ['inset(10% 8% 10% 8% round 18px)', 'inset(0% 0% 0% 0% round 18px)'], duration: 1300 }, 80)
                .add(img ?? [], { scale: [1.22, 1.06], duration: 1600 }, 80)
                .add(body, { opacity: [0, 1], y: [16, 0], duration: 800, delay: stagger(70) }, 320);
            if (img) animate(img, { y: ['-3.5%', '3.5%'], ease: 'linear', autoplay: scrub(card) });
        });
    });

    return (
        <section className="section features" id="features" ref={root} aria-labelledby="features-title">
            <div className="wrap">
                <div className="section-head">
                    <h2 className="h2" id="features-title" data-reveal>
                        Tools for 2D and 3D in one editor
                    </h2>
                    <p className="lead" data-reveal>
                        Sprites, tilemaps and 2D lights, or PBR meshes, terrain and cascaded shadows: one editor and one
                        runtime for both.
                    </p>
                </div>
                <div className="bento">
                    {CARDS.map((c) => (
                        <article className={`card glass card--${c.key}`} key={c.key}>
                            <div className="card__media">
                                <div className="card__zoom">
                                    <img src={c.img} width={c.w} height={c.h} alt={c.alt} loading="lazy" decoding="async" />
                                </div>
                            </div>
                            <div className="card__body">
                                <h3 className="h3">{c.title}</h3>
                                <p className="body">{c.text}</p>
                                <a className="text-link" href={c.link.href}>
                                    {c.link.label} <ArrowIcon />
                                </a>
                            </div>
                        </article>
                    ))}
                </div>
            </div>
        </section>
    );
}
