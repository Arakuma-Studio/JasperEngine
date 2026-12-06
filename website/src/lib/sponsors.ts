import namespaceLogo from '../assets/sponsors/namespace.svg';

export interface Sponsor {
    name: string;
    /** What the sponsor gives, for the link's accessible name. */
    gives: string;
    href: string;
    logo: string;
    /** The logo's intrinsic size, so it reserves its space before it loads. */
    width: number;
    height: number;
}

/** The "Sponsored by" strip under the hero. Add a sponsor here; the marquee repeats the list to fill. */
export const SPONSORS: Sponsor[] = [
    {
        name: 'Namespace',
        gives: 'CI runners through its open-source program',
        href: 'https://namespace.so/github-actions/?utm_source=oss&utm_campaign=jasperengine',
        logo: namespaceLogo,
        width: 665,
        height: 158,
    },
];
