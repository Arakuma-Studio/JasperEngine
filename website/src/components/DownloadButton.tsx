import { useState } from 'react';
import { formatBytes, formatDate, FORMAT_LABEL } from '../lib/format';
import { useDesktopPlatform } from '../lib/hooks';
import { PLATFORM_LABEL } from '../lib/os';
import { downloadHref, primaryAsset, REPO_URL, type NightlyState } from '../lib/releases';
import { DownloadIcon, GitHubIcon } from './Icons';
import { PlatformMenu } from './PlatformMenu';

interface Props {
    state: NightlyState;
    /** The hero's version adds the GitHub link and the larger size. */
    hero?: boolean;
}

/**
 * The download flow: one button for the visitor's system (the newest nightly's file itself), an
 * "Other platforms" menu beside it, and a line saying exactly what the button downloads.
 */
export function DownloadButton({ state, hero = false }: Props) {
    const platform = useDesktopPlatform();
    const [started, setStarted] = useState<string | null>(null);
    const size = hero ? ' btn--large' : '';

    const asset = state.status === 'ok' && platform ? primaryAsset(state.nightly, platform) : null;

    let meta: string;
    if (platform === null) meta = 'The editor runs on Windows, macOS and Linux.';
    else if (state.status === 'ok')
        meta = asset
            ? `Nightly ${formatDate(state.nightly.date)} · ${FORMAT_LABEL[asset.format]} · ${formatBytes(asset.size)}`
            : `Nightly ${formatDate(state.nightly.date)}`;
    else if (state.status === 'loading') meta = 'Latest nightly build';
    else meta = 'Opens the nightly builds on GitHub';

    return (
        <div className="dl">
            <div className={hero ? 'dl__row glass dl__row--dock' : 'dl__row'}>
                {platform === null ? (
                    <PlatformMenu
                        state={state}
                        triggerClassName={`btn btn--primary${size} dl__main`}
                        triggerLabel={
                            <>
                                <DownloadIcon />
                                <span>Choose your platform</span>
                            </>
                        }
                    />
                ) : (
                    <>
                        <a
                            className={`btn btn--primary${size} dl__main`}
                            href={platform === undefined ? '/download/' : downloadHref(state, platform)}
                            data-magnet={hero ? '' : undefined}
                            onClick={() => {
                                if (asset) setStarted(asset.name);
                            }}
                        >
                            <DownloadIcon />
                            <span>{platform ? `Download for ${PLATFORM_LABEL[platform]}` : 'Download'}</span>
                        </a>
                        <PlatformMenu
                            state={state}
                            triggerClassName={`btn btn--glass${size} dl__other`}
                            triggerLabel={<span>Other platforms</span>}
                        />
                    </>
                )}
                {hero ? (
                    <a className={`btn btn--glass${size} dl__gh`} href={REPO_URL}>
                        <GitHubIcon />
                        <span className="dl__gh-label">GitHub</span>
                    </a>
                ) : null}
            </div>
            <p className="dl__meta" aria-live="polite">
                {started ? (
                    <>
                        Downloading <span className="dl__file">{started}</span>.{' '}
                        <a className="text-link" href={`/download/#${platform ?? ''}`}>
                            Install steps
                        </a>
                    </>
                ) : (
                    <>
                        <span className={`dot${state.status === 'unavailable' ? ' dot--warn' : ''}`} aria-hidden="true" />
                        {meta}
                    </>
                )}
            </p>
        </div>
    );
}
