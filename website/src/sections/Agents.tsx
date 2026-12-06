import { animate, createTimeline, stagger } from 'animejs';
import { useRef } from 'react';
import { ArrowIcon, ClaudeIcon, CursorIcon } from '../components/Icons';
import { LINKS } from '../lib/links';
import { useMotion, whenVisible } from '../lib/motion';

// docs/mcp/README.md and docs/mcp/cli.md.
const SESSION: { kind: 'comment' | 'cmd' | 'url'; text: string }[] = [
    { kind: 'comment', text: '# The agent starts the editor over stdio' },
    { kind: 'cmd', text: 'jasperengine-editor mcp --project ~/games/demo --headless' },
    { kind: 'comment', text: '# or attaches to the one you have open' },
    { kind: 'url', text: 'http://127.0.0.1:47615/mcp' },
    { kind: 'comment', text: '# Every tool runs from a shell too' },
    { kind: 'cmd', text: 'jasperengine-editor call --project ~/games/demo create-entity --name Box --type box' },
    { kind: 'cmd', text: 'jasperengine-editor call screenshot --view game --image-dir build/shots' },
];

export function Agents() {
    const root = useRef<HTMLElement>(null);

    useMotion(root, (scope) => {
        const el = root.current;
        if (!el || scope.matches.reduce) return;
        const cleanups: (() => void)[] = [];

        const copy = el.querySelector('.split__copy');
        if (copy) {
            const tl = createTimeline({ autoplay: whenVisible(copy), defaults: { ease: 'out(4)' } }).add(
                copy.querySelectorAll('[data-reveal]'),
                { opacity: [0, 1], y: [26, 0], duration: 1000, delay: stagger(80) },
                0,
            );
            const count = copy.querySelector<HTMLElement>('[data-count]');
            if (count) {
                const end = Number(count.dataset.count);
                const n = { v: 0 };
                count.textContent = '0';
                tl.add(n, {
                    v: end,
                    duration: 1600,
                    ease: 'out(3)',
                    onUpdate: () => {
                        count.textContent = String(Math.round(n.v));
                    },
                }, 250);
                cleanups.push(() => (count.textContent = String(end)));
            }
            tl.add(copy.querySelectorAll('.clients li'), { opacity: [0, 1], scale: [0.9, 1], duration: 700, delay: stagger(70) }, 600);
        }

        // The session types itself out, line by line, at a typist's pace.
        const term = el.querySelector('.term');
        if (term) {
            const tl = createTimeline({ autoplay: whenVisible(term, '15%') }).add(
                term,
                { opacity: [0, 1], y: [50, 0], scale: [0.97, 1], duration: 1100, ease: 'out(4)' },
                0,
            );
            let at = 500;
            term.querySelectorAll<HTMLElement>('.term__text').forEach((line) => {
                const len = Math.max(1, line.textContent?.length ?? 1);
                const typed = line.dataset.kind === 'cmd';
                const duration = typed ? Math.min(1600, len * 22) : 260;
                tl.add(line, {
                    clipPath: ['inset(0 100% 0 0)', 'inset(0 0% 0 0)'],
                    duration,
                    ease: typed ? `steps(${len})` : 'out(2)',
                }, at);
                at += duration + (typed ? 260 : 120);
            });
            tl.add(term.querySelector('.term__caret') ?? [], { opacity: [0, 1], duration: 10 }, at);
            animate(term.querySelector('.term__caret') ?? [], { opacity: [1, 0], duration: 560, loop: true, alternate: true, ease: 'steps(1)' });
        }
        return () => cleanups.forEach((f) => f());
    });

    return (
        <section className="section" id="agents" ref={root} aria-labelledby="agents-title">
            <div className="wrap split split--flip">
                <div className="split__copy">
                    <h2 className="h2" id="agents-title" data-reveal>
                        An editor AI agents can drive
                    </h2>
                    <p className="lead" data-reveal>
                        The editor is an MCP server with <span data-count="340">340</span>+ tools. An agent builds scenes,
                        writes scripts, plays the game and takes screenshots in the real editor.
                    </p>
                    <ul className="ticks" data-reveal>
                        <li>Every edit goes through the editor&rsquo;s commands, so Ctrl+Z undoes it</li>
                        <li>Runs headless for CI, or beside you in the open editor</li>
                        <li>Bring your own agent, model and API account</li>
                    </ul>
                    <ul className="clients" aria-label="Works with">
                        <li>
                            <ClaudeIcon /> Claude Code
                        </li>
                        <li>Codex</li>
                        <li>
                            <CursorIcon /> Cursor
                        </li>
                        <li>Any MCP client</li>
                    </ul>
                    <p className="links" data-reveal>
                        <a className="text-link" href={LINKS.mcp}>
                            Connect an agent <ArrowIcon />
                        </a>
                        <a className="text-link" href={LINKS.mcpTools}>
                            Browse the tool reference <ArrowIcon />
                        </a>
                    </p>
                </div>
                <div className="term glass" role="group" aria-label="Connecting an agent and calling tools from a shell">
                    <div className="code-window__bar">
                        <span className="code-window__lights" aria-hidden="true">
                            <span />
                            <span />
                            <span />
                        </span>
                        <span className="code-window__title">Terminal</span>
                    </div>
                    <pre className="code term__body">
                        <code>
                            {SESSION.map((l, i) => (
                                <span className={`term__line term__line--${l.kind}`} key={i}>
                                    {l.kind === 'cmd' ? (
                                        <span className="term__prompt" aria-hidden="true">
                                            $
                                        </span>
                                    ) : null}
                                    <span className="term__text" data-kind={l.kind}>
                                        {l.text}
                                    </span>
                                </span>
                            ))}
                            <span className="term__line">
                                <span className="term__prompt" aria-hidden="true">
                                    $
                                </span>
                                <span className="term__caret" aria-hidden="true" />
                            </span>
                        </code>
                    </pre>
                </div>
            </div>
        </section>
    );
}
