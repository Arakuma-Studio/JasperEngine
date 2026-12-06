import { animate, stagger } from 'animejs';
import { useEffect, useRef, useState, type KeyboardEvent } from 'react';
import { ArrowIcon } from '../components/Icons';
import { doc, LINKS } from '../lib/links';
import { useMotion, whenVisible } from '../lib/motion';

// The areas and highlights of README.md's feature table.
const AREAS: { id: string; name: string; items: string[]; guide: { href: string; label: string } }[] = [
    {
        id: 'rendering',
        name: 'Rendering',
        items: [
            'PBR with cascaded and soft shadows',
            'Baked lighting with animated light effects',
            'Sky IBL, SSAO, SSR and reflection probes',
            'Height and volumetric fog, volumetric clouds',
            'A mobile-first post-processing stack',
            '40+ ready-made shaders, and custom ones',
            'Mesh LOD with cross-fade',
        ],
        guide: { href: doc('docs/rendering/shadows.md'), label: 'Read about shadows' },
    },
    {
        id: '2d',
        name: '2D',
        items: [
            'Sprites and Aseprite import',
            'Tilemaps: rectangle, isometric, hex and autotiling',
            '2D lights, normal maps and shadow casters',
            'A pixel-perfect camera',
        ],
        guide: { href: doc('docs/tilemaps.md'), label: 'Read about tilemaps' },
    },
    {
        id: 'world',
        name: 'World building',
        items: [
            'Terrain with sculpting, clipmap LOD, grass and trees',
            'Voxel volumes for caves and digging',
            'Splines for roads, walls and rivers',
            'Navigation: navmeshes, crowds and grid A*',
        ],
        guide: { href: doc('docs/terrain.md'), label: 'Read about terrain' },
    },
    {
        id: 'animation',
        name: 'Animation',
        items: [
            'Animation Clips, also from glTF and FBX models',
            'Animator state machines, layers and Avatar Masks',
            'Humanoid retargeting',
            'Pose-to-pose animation',
            'GPU crowds with vertex animation',
            'Lattice deformers and tweens',
        ],
        guide: { href: doc('docs/animation-clips.md'), label: 'Read about Animation Clips' },
    },
    {
        id: 'physics',
        name: 'Physics',
        items: [
            'Box2D and Jolt',
            "Unity's Rigidbody fields, joints and collision callbacks",
            'Ragdolls',
            'Placing objects with physics in the editor',
        ],
        guide: { href: doc('docs/mcp/guide/physics.md'), label: 'Read about physics' },
    },
    {
        id: 'ui',
        name: 'UI',
        items: [
            'HTML and CSS UI with flexbox, grid and Lua',
            'A Unity-style component UI with Canvas Scaler',
            'Multi-touch and on-screen sticks',
            'Safe areas for notches and rounded corners',
        ],
        guide: { href: LINKS.htmlUi, label: 'Read about HTML UI' },
    },
    {
        id: 'audio',
        name: 'Audio and video',
        items: [
            'Audio Mixer with effects and snapshots',
            '3D sound',
            'A built-in library of CC0 sounds',
            'A Video Player: WebM AV1 everywhere, MP4 through the platform',
        ],
        guide: { href: doc('docs/mcp/guide/audio.md'), label: 'Read about audio' },
    },
    {
        id: 'editor',
        name: 'Editor windows',
        items: [
            'Animation window and Animator',
            'Particle Effect and Visual Effect Designer',
            'Procedural Material and Title Designer',
            'Profiler',
            'Git and Subversion built in',
        ],
        guide: { href: LINKS.features, label: 'Read the full feature list' },
    },
];

export function Engine() {
    const root = useRef<HTMLElement>(null);
    const [active, setActive] = useState(0);
    const tabs = useRef<(HTMLButtonElement | null)[]>([]);
    const first = useRef(true);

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
        const panel = el.querySelector('.engine');
        if (panel) {
            animate(el.querySelectorAll('.engine__tab'), {
                opacity: [0, 1],
                x: [-18, 0],
                duration: 800,
                delay: stagger(45),
                ease: 'out(4)',
                autoplay: whenVisible(panel),
            });
            animate(el.querySelector('.engine__panel') ?? [], {
                opacity: [0, 1],
                scale: [0.97, 1],
                duration: 1100,
                ease: 'out(4)',
                autoplay: whenVisible(panel),
            });
        }
    });

    // A new area's items arrive one after another; the lit pill slides to the selected tab.
    useEffect(() => {
        const el = root.current;
        if (!el) return;
        const reduce = window.matchMedia('(prefers-reduced-motion: reduce)').matches;
        const pill = el.querySelector<HTMLElement>('.engine__pill');
        const tab = tabs.current[active];
        if (pill && tab) {
            const y = tab.offsetTop;
            if (first.current || reduce) pill.style.transform = `translateY(${y}px)`;
            else animate(pill, { y, duration: 520, ease: 'out(4)' });
        }
        if (first.current) {
            first.current = false;
            return;
        }
        if (reduce) return;
        animate(el.querySelectorAll('.engine__item'), {
            opacity: [0, 1],
            y: [14, 0],
            duration: 560,
            delay: stagger(40),
            ease: 'out(3)',
        });
    }, [active]);

    const onKeyDown = (e: KeyboardEvent) => {
        const n = AREAS.length;
        let next = -1;
        if (e.key === 'ArrowDown' || e.key === 'ArrowRight') next = (active + 1) % n;
        else if (e.key === 'ArrowUp' || e.key === 'ArrowLeft') next = (active - 1 + n) % n;
        else if (e.key === 'Home') next = 0;
        else if (e.key === 'End') next = n - 1;
        if (next < 0) return;
        e.preventDefault();
        setActive(next);
        tabs.current[next]?.focus();
    };

    const area = AREAS[active]!;

    return (
        <section className="section" id="engine" ref={root} aria-labelledby="engine-title">
            <div className="wrap">
                <div className="section-head">
                    <h2 className="h2" id="engine-title" data-reveal>
                        Everything in the engine, by area
                    </h2>
                    <p className="lead" data-reveal>
                        The highlights of each area. The full list, with what each feature does, is in the feature
                        reference.
                    </p>
                </div>
                <div className="engine">
                    <div className="engine__tabs" role="tablist" aria-label="Engine areas" aria-orientation="vertical" onKeyDown={onKeyDown}>
                        <span className="engine__pill" aria-hidden="true" />
                        {AREAS.map((a, i) => (
                            <button
                                key={a.id}
                                ref={(b) => {
                                    tabs.current[i] = b;
                                }}
                                type="button"
                                role="tab"
                                id={`engine-tab-${a.id}`}
                                aria-selected={i === active}
                                aria-controls="engine-panel"
                                tabIndex={i === active ? 0 : -1}
                                className="engine__tab"
                                onClick={() => setActive(i)}
                            >
                                {a.name}
                            </button>
                        ))}
                    </div>
                    <div
                        className="engine__panel glass"
                        role="tabpanel"
                        id="engine-panel"
                        aria-labelledby={`engine-tab-${area.id}`}
                    >
                        <h3 className="h3 engine__name">{area.name}</h3>
                        <ul className="engine__list">
                            {area.items.map((item) => (
                                <li className="engine__item" key={item}>
                                    {item}
                                </li>
                            ))}
                        </ul>
                        <a className="text-link engine__guide" href={area.guide.href}>
                            {area.guide.label} <ArrowIcon />
                        </a>
                    </div>
                </div>
            </div>
        </section>
    );
}
