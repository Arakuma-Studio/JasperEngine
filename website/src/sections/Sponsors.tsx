import { animate, stagger, type JSAnimation } from 'animejs';
import { useRef } from 'react';
import { useMotion, whenVisible } from '../lib/motion';
import { SPONSORS } from '../lib/sponsors';

// Each half of the loop holds at least this many logos, so the strip is full on a wide screen.
const MIN_PER_GROUP = 6;
const SPEED_PX_PER_S = 38;

/**
 * "Sponsored by": an endless strip of sponsor logos. The list is drawn twice and the track slides
 * by one copy's width before it wraps, so the seam never shows. Hover or focus eases it to a stop;
 * reduced motion shows the list once, still.
 */
export function Sponsors() {
    const root = useRef<HTMLElement>(null);
    const repeat = Math.max(1, Math.ceil(MIN_PER_GROUP / SPONSORS.length));

    useMotion(root, (scope) => {
        const el = root.current;
        const track = el?.querySelector<HTMLElement>('.marquee__track');
        const group = el?.querySelector<HTMLElement>('.marquee__group');
        if (!el || !track || !group || scope.matches.reduce) return;

        animate(el.querySelectorAll('.sponsors__label, .marquee'), {
            opacity: [0, 1],
            y: [16, 0],
            duration: 900,
            delay: stagger(120),
            ease: 'out(4)',
            autoplay: whenVisible(el, '4%'),
        });

        // One group's width plus the gap after it: sliding by exactly that lands on the copy.
        const span = () => group.offsetWidth + parseFloat(getComputedStyle(track).columnGap || '0');
        let loop: JSAnimation = animate(track, {
            x: [0, -span()],
            duration: (span() / SPEED_PX_PER_S) * 1000,
            ease: 'linear',
            loop: true,
        });
        // The playback rate eases down and up rather than the strip stopping dead. (A rate of exactly 0
        // would divide by zero in the timer, so it slows to a crawl and then pauses.)
        let held = 0;
        const hold = () => {
            held++;
            animate(loop, { speed: 0.02, duration: 450, ease: 'out(2)', onComplete: () => held && loop.pause() });
        };
        const release = () => {
            held = Math.max(0, held - 1);
            if (held) return;
            loop.play();
            animate(loop, { speed: 1, duration: 700, ease: 'out(2)' });
        };
        const marquee = el.querySelector<HTMLElement>('.marquee');
        marquee?.addEventListener('pointerenter', hold);
        marquee?.addEventListener('pointerleave', release);
        marquee?.addEventListener('focusin', hold);
        marquee?.addEventListener('focusout', release);

        let t = 0;
        const onResize = () => {
            clearTimeout(t);
            t = window.setTimeout(() => {
                loop.revert();
                loop = animate(track, { x: [0, -span()], duration: (span() / SPEED_PX_PER_S) * 1000, ease: 'linear', loop: true });
            }, 200);
        };
        window.addEventListener('resize', onResize);
        return () => {
            marquee?.removeEventListener('pointerenter', hold);
            marquee?.removeEventListener('pointerleave', release);
            marquee?.removeEventListener('focusin', hold);
            marquee?.removeEventListener('focusout', release);
            window.removeEventListener('resize', onResize);
            clearTimeout(t);
            loop.revert();
        };
    });

    const group = (copy: boolean) => (
        <ul className="marquee__group" aria-hidden={copy || undefined}>
            {Array.from({ length: repeat }, (_, k) =>
                SPONSORS.map((s) => {
                    const echo = copy || k > 0;
                    return (
                        <li key={`${k}-${s.name}`} className="marquee__item" aria-hidden={echo || undefined}>
                            <a
                                className="marquee__link"
                                href={s.href}
                                tabIndex={echo ? -1 : undefined}
                                aria-label={`${s.name}: ${s.gives}`}
                            >
                                <img src={s.logo} width={s.width} height={s.height} alt={s.name} loading="lazy" decoding="async" />
                            </a>
                        </li>
                    );
                }),
            )}
        </ul>
    );

    return (
        <section className="sponsors" ref={root} aria-labelledby="sponsors-title">
            <div className="wrap sponsors__inner">
                <h2 className="sponsors__label" id="sponsors-title">
                    Sponsored by
                </h2>
                <div className="marquee">
                    <div className="marquee__track">
                        {group(false)}
                        {group(true)}
                    </div>
                </div>
            </div>
        </section>
    );
}
