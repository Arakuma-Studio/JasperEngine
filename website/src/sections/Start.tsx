import { animate, createTimeline, stagger } from 'animejs';
import { createDrawable } from 'animejs/svg';
import { useRef } from 'react';
import { ArrowIcon, ExternalIcon, GitHubIcon } from '../components/Icons';
import { LINKS } from '../lib/links';
import { scrub, useMotion, whenVisible } from '../lib/motion';

const STEPS = [
    {
        title: 'Download the editor',
        text: 'Windows .zip, macOS .dmg, or Linux .AppImage and .zip, from the newest nightly.',
        link: { href: '/download/', label: 'See every download' },
    },
    {
        title: 'Start from a template',
        text: 'The Project Hub creates a project from a template: 3D, 2D, 2D Pixel Art or UI.',
        link: { href: LINKS.readme, label: 'Read the README' },
    },
    {
        title: 'Build for any target',
        text: 'Build Settings makes a game for every platform: a prebuilt player in seconds, or a compiled project.',
        link: { href: LINKS.shipping, label: 'Read the shipping guide' },
    },
];

export function Start() {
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
        const steps = el.querySelector('.steps');
        if (steps) {
            // The rail draws itself with the scroll and each step lights up as it is reached.
            const rail = createDrawable(steps.querySelectorAll('.steps__rail path'));
            animate(rail, { draw: ['0 0', '0 1'], ease: 'linear', autoplay: scrub(steps, 'end-=10% start', 'center center', 0.6) });
            createTimeline({ autoplay: whenVisible(steps, '12%'), defaults: { ease: 'out(4)' } })
                .add(steps.querySelectorAll('.step'), { opacity: [0, 1], y: [40, 0], duration: 1000, delay: stagger(140) }, 0)
                .add(steps.querySelectorAll('.step__n'), { scale: [0.4, 1], rotate: [-25, 0], duration: 900, delay: stagger(140), ease: 'outBack(2)' }, 120);
        }
        const source = el.querySelector('.source');
        if (source) {
            animate(source, { opacity: [0, 1], y: [30, 0], duration: 1000, ease: 'out(4)', autoplay: whenVisible(source) });
        }
    });

    return (
        <section className="section" id="start" ref={root} aria-labelledby="start-title">
            <div className="wrap">
                <div className="section-head">
                    <h2 className="h2" id="start-title" data-reveal>
                        From download to your first build
                    </h2>
                    <p className="lead" data-reveal>
                        A script is a Lua table with Unity&rsquo;s lifecycle, and the Project Hub sets up the rest.
                    </p>
                </div>
                <div className="steps">
                    <svg className="steps__rail" viewBox="0 0 1000 20" preserveAspectRatio="none" aria-hidden="true">
                        <path d="M0 10H1000" />
                    </svg>
                    <ol className="steps__list">
                        {STEPS.map((s, i) => (
                            <li className="step glass" key={s.title}>
                                <span className="step__n" aria-hidden="true">
                                    {i + 1}
                                </span>
                                <h3 className="h3">{s.title}</h3>
                                <p className="body">{s.text}</p>
                                <a className="text-link" href={s.link.href}>
                                    {s.link.label} <ArrowIcon />
                                </a>
                            </li>
                        ))}
                    </ol>
                </div>
                <div className="source glass">
                    <div className="source__copy">
                        <h3 className="h3">Or build it from source</h3>
                        <p className="body">On Linux, Docker is all the build needs. Windows and macOS build with CMake.</p>
                        <a className="text-link" href={LINKS.gettingStarted}>
                            Read the build instructions <ExternalIcon />
                        </a>
                    </div>
                    <pre className="code source__code">
                        <code>
                            <span className="tok-c"># Build the editor, then open it</span>
                            {'\n'}
                            <span className="tok-p">$ </span>tools/build.sh linux{'\n'}
                            <span className="tok-p">$ </span>build/linux/editor-install/bin/jasperengine-editor
                        </code>
                    </pre>
                    <a className="btn btn--glass btn--small source__gh" href={LINKS.github}>
                        <GitHubIcon /> Clone on GitHub
                    </a>
                </div>
            </div>
        </section>
    );
}
