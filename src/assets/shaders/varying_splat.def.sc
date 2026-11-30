vec3 v_worldPos     : TEXCOORD0 = vec3(0.0, 0.0, 0.0);
vec3 v_normal       : TEXCOORD1 = vec3(0.0, 1.0, 0.0);
vec4 v_weightsLow   : TEXCOORD2 = vec4(0.0, 0.0, 0.0, 0.0);
vec4 v_weightsHigh  : TEXCOORD3 = vec4(0.0, 0.0, 0.0, 0.0);
vec3 v_localPos     : TEXCOORD4 = vec3(0.0, 0.0, 0.0);
vec3 v_localNormal  : TEXCOORD5 = vec3(0.0, 1.0, 0.0);
float v_fade        : TEXCOORD6 = 1.0;

vec3 a_position  : POSITION;
vec3 a_normal    : NORMAL;
vec4 a_texcoord0 : TEXCOORD0;
vec3 a_texcoord1 : TEXCOORD1;
vec4 a_texcoord2 : TEXCOORD2;
