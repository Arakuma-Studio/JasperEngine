// The sun's light in the analytic fog behind the volumetric distance, which the volumetric fog's
// target holds with the near part it marched (volumetric_fog.frag): it grows with the distance of
// the surface, so where texels of other depths or other rays meet (the denoise, the composite's
// upsample) each is taken to the ray and depth of the reader first. Without a shadow that is exact:
// the fog stays the analytic one. Include includes/height_fog.glsl first (its block has the distance).

#ifndef FAR_FOG_GLSL
#define FAR_FOG_GLSL

// the camera's rays, affine over the camera UV
struct FarFogRays {
    vec3 origin;
    vec3 originX;
    vec3 originY;
    vec3 end;            // on the far plane
    vec3 endX;
    vec3 endY;
    float farClip;
    bool perspective;
};

// the light behind the volumetric distance along one ray, up to a surface
struct FarFog {
    vec3 dir;
    float surface;           // its distance
    float nearTransmittance; // the analytic fog's up to there or the volumetric distance; 1: not known, or the sky
    float opacity;           // what the fog behind it adds to the ray's opacity: 0 nearer than it, and over the sky
};

vec3 farFogPoint(vec3 ndc){
    vec4 world = heightFog.invViewProjection * vec4(ndc, 1.0);
    return world.xyz / world.w;
}

// rays not needed yet, for a variable that is set only in a branch (HLSL wants a value on every path)
FarFogRays farFogNoRays(){
    return FarFogRays(vec3(0.0), vec3(0.0), vec3(0.0), vec3(0.0), vec3(0.0), vec3(0.0), 0.0, true);
}

FarFogRays farFogRays(float farClip){
    FarFogRays rays;
    rays.farClip = farClip;
    vec4 eye = heightFog.invViewProjection[2];
    rays.perspective = abs(eye.w) > 1e-7;
    if (rays.perspective){
        rays.origin = eye.xyz / eye.w;
        rays.originX = vec3(0.0);
        rays.originY = vec3(0.0);
    }else{
        rays.origin = farFogPoint(vec3(-1.0, -1.0, -1.0));
        rays.originX = farFogPoint(vec3(1.0, -1.0, -1.0)) - rays.origin;
        rays.originY = farFogPoint(vec3(-1.0, 1.0, -1.0)) - rays.origin;
    }
    rays.end = farFogPoint(vec3(-1.0, -1.0, 1.0));
    rays.endX = farFogPoint(vec3(1.0, -1.0, 1.0)) - rays.end;
    rays.endY = farFogPoint(vec3(-1.0, 1.0, 1.0)) - rays.end;
    return rays;
}

float farFogTransmittance(vec3 origin, vec3 dir, float t){
    return max(exp(-heightFogOpticalDepth(origin, dir, 0.0, t)), 1.0 - heightFog.extinction_base_H_maxOpacity.w);
}

// along the ray of a camera UV to the linear depth z (view distance / far)
FarFog farFog(FarFogRays rays, vec2 uv, float z){
    vec3 origin = rays.origin + rays.originX * uv.x + rays.originY * uv.y;
    vec3 ray = rays.end + rays.endX * uv.x + rays.endY * uv.y - origin;
    float len = length(ray);
    FarFog fog;
    fog.dir = ray / len;
    fog.nearTransmittance = 1.0;
    fog.opacity = 0.0;
    fog.surface = rays.perspective ? len * z : len - (1.0 - z) * rays.farClip;
    float marched = heightFog.start_volumetric_maxDist_inscatter.y;
    if (z < 0.999999){
        fog.nearTransmittance = farFogTransmittance(origin, fog.dir, min(fog.surface, marched));
        if (fog.surface > marched)
            fog.opacity = fog.nearTransmittance - farFogTransmittance(origin, fog.dir, fog.surface);
    }
    return fog;
}

// a ray that is known to have none of that light
FarFog farFogNone(){
    return FarFog(vec3(0.0, 0.0, 1.0), 1.0, 1.0, 0.0);
}

// The linear depth nothing behind the volumetric distance is nearer than, on this ray and the rays of
// the texels about it (a surface at z is `surface` away): below it farFog need not be called
float farFogStart(float z, float surface, float farClip){
    float marched = heightFog.start_volumetric_maxDist_inscatter.y;
    bool perspective = abs(heightFog.invViewProjection[2].w) > 1e-7;
    return 0.9 * (perspective ? marched * z / surface : z + (marched - surface) / farClip);
}

// Takes the scattering s and the transmittance t of a texel that ends at `texel` to the ray and depth of
// `reader`: the fog between is lit as the texel's whole ray is on average, exact in full light and in
// full shadow
void farFogMove(inout vec3 s, inout float t, FarFog texel, FarFog reader){
    bool nearParts = texel.nearTransmittance < 1.0 && reader.nearTransmittance < 1.0;
    if (!nearParts && texel.opacity == 0.0 && reader.opacity == 0.0)
        return;
    // volumes and noise in the near part hide the light behind it too
    float k = clamp(t / max(texel.nearTransmittance < 1.0 ? texel.nearTransmittance : reader.nearTransmittance, 1e-4), 0.0, 1.0);
    float moved = nearParts ? k * reader.nearTransmittance : t;
    vec3 sun = heightFogSunInscatter(reader.dir);
    vec3 color = heightFogColor(reader.dir);
    vec3 sunlit = s - color * (1.0 - t);
    float full = dot(sun, vec3(1.0)) * (1.0 - t + k * texel.opacity);
    float visibility = clamp(dot(sunlit, vec3(1.0)) / max(full, 1e-6), 0.0, 1.0);
    s = max(s + color * (t - moved) + sun * (visibility * (t - moved + k * (reader.opacity - texel.opacity))), vec3(0.0));
    t = moved;
}

#endif
