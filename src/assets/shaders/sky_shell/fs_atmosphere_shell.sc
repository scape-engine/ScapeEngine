$input v_worldPos, v_normal, v_localPos, v_shell

#include "../common/common.sh"
#include "../includes/sky_grade.sh"

//
// The air seen from far (AtmosphereShellMaterial), as the reference game
// draws a planet's from space: the graded sky (sky_grade.sh) from the viewer
// to the shell's point. In radii throughout, the centre at the origin
//

uniform vec4 u_atmosphereShell;   // x = radius, y = fade altitude, z = fade length, w = edge scale
uniform vec4 u_atmosphereShow;    // y = 1: into the HDR layer (linear light), z = depth faded in

uniform vec4 u_lightCounts;  // x = directional lights
uniform vec4 u_dirLight_direction[4];

void main()
{
    float radius = u_atmosphereShell.x;
    float altitude = v_shell.x * v_shell.y;
    float top = SkyGradeTop();
    float scale = 1.0 + u_atmosphereAir.x * mix(u_atmosphereShow.z, 1.0,
                                                1.0 - clamp((altitude - u_atmosphereShell.y) / u_atmosphereShell.z, 0.0, 1.0));

    vec3 centre = mul(u_model[0], vec4(0.0, 0.0, 0.0, 1.0)).xyz;
    vec3 view = mul(u_invView, vec4(0.0, 0.0, 0.0, 1.0)).xyz;
    vec3 eye = (view - centre) / radius * (top / scale);
    vec4 graded = SkyGradeShade(eye, v_localPos, altitude, radius, scale,
                                -u_dirLight_direction[0].xyz, -u_dirLight_direction[1].xyz,
                                -u_dirLight_direction[2].xyz, u_lightCounts.x);

    // The game draws its far side, its colour times alpha added; the depth
    // test hides it behind the planet. Into the HDR layer, linear light (the
    // layer tone maps it); else display colour over the scene
    vec3 shell = graded.rgb * v_shell.y;
    gl_FragColor = vec4(u_atmosphereShow.y > 0.5 ? shell : toGamma(shell), graded.a * v_shell.z);
}
