vec4 blood_material(uint slot, vec2 uv, vec2 size, vec4 fill) {
    if (slot != 1u) return fill;
    vec3 blue = vec3(0.12, 0.39, 1.0);
    return mix(fill, vec4(blue * fill.a, fill.a), smoothstep(0.0, 1.0, uv.x));
}
