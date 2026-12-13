import { useState } from 'react';
import { useI18n } from '../i18n';
import { formatBytes, formatDate, FORMAT_LABEL } from '../lib/format';
import { PLATFORM_LABEL } from '../lib/os';
import { downloadHref, primaryAsset, type NightlyState } from '../lib/releases';
import { DownloadIcon } from './Icons';

interface Props {
    state: NightlyState;
    /** The hero variant uses a larger button. */
    hero?: boolean;
}

/** The download flow is Windows-only; the hero variant changes its size, not its target. */
export function DownloadButton({ state, hero = false }: Props) {
    const { lang, t, paths } = useI18n();
    const [started, setStarted] = useState<string | null>(null);
    const size = hero ? ' btn--large' : '';
    const asset = state.status === 'ok' ? primaryAsset(state.nightly, 'windows') : null;

    let meta: string;
    if (state.status === 'ok') {
        const nightly = t.dl.nightly(formatDate(state.nightly.date, lang));
        meta = asset ? `${nightly} · ${FORMAT_LABEL[asset.format]} · ${formatBytes(asset.size, lang)}` : nightly;
    } else if (state.status === 'loading') meta = t.dl.loading;
    else meta = t.dl.unavailable;

    return (
        <div className="dl">
            <div className={hero ? 'dl__row glass dl__row--dock' : 'dl__row'}>
                <a
                    className={`btn btn--primary${size} dl__main`}
                    href={downloadHref(state, 'windows')}
                    data-magnet={hero ? '' : undefined}
                    onClick={() => {
                        if (asset) setStarted(asset.name);
                    }}
                >
                    <DownloadIcon />
                    <span>{t.dl.downloadFor(PLATFORM_LABEL.windows)}</span>
                </a>
            </div>
            <p className="dl__meta" aria-live="polite">
                {started ? (
                    <>
                        {t.dl.downloading} <span className="dl__file">{started}</span>.{' '}
                        <a className="text-link" href={`${paths.download}#platforms`}>
                            {t.dl.installSteps}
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
