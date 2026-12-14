vec3 v_worldPos  : TEXCOORD0 = vec3(0.0, 0.0, 0.0);
vec3 v_normal    : TEXCOORD1 = vec3(0.0, 1.0, 0.0);
vec4 v_tiles     : TEXCOORD2 = vec4(0.0, 0.0, 0.0, 0.0);
vec3 v_centrePos : TEXCOORD3 = vec3(0.0, 0.0, 0.0);
vec3 v_up        : TEXCOORD4 = vec3(0.0, 1.0, 0.0);
vec3 v_centreNormal : TEXCOORD5 = vec3(0.0, 1.0, 0.0);
float v_fade     : TEXCOORD6 = 1.0;
vec3 v_axisX    : TEXCOORD7 = vec3(1.0, 0.0, 0.0);
vec3 v_axisY    : TEXCOORD8 = vec3(0.0, 1.0, 0.0);

vec3 a_position  : POSITION;
vec3 a_normal    : NORMAL;
vec4 a_texcoord0 : TEXCOORD0;
vec3 a_texcoord1 : TEXCOORD1;
vec3 a_texcoord2 : TEXCOORD2;

// the model matrix per instance (instanced draws)
vec4 i_data0 : TEXCOORD31;
vec4 i_data1 : TEXCOORD30;
vec4 i_data2 : TEXCOORD29;
vec4 i_data3 : TEXCOORD28;
vec4 i_data4 : TEXCOORD27;  // the anchor
