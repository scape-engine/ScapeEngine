vec3 a_position  : POSITION;
vec2 a_texcoord0 : TEXCOORD0;
float v_depth    : TEXCOORD0;
float v_fade     : TEXCOORD1 = 1.0;
vec2 v_texcoord0 : TEXCOORD2 = vec2(0.0, 0.0);  // masked draws

// four bones and their weights (skinned draws)
vec4 a_indices : BLENDINDICES;
vec4 a_weight : BLENDWEIGHT;

// the model matrix per instance (instanced draws)
vec4 i_data0 : TEXCOORD31;
vec4 i_data1 : TEXCOORD30;
vec4 i_data2 : TEXCOORD29;
vec4 i_data3 : TEXCOORD28;
vec4 i_data4 : TEXCOORD27;  // the anchor (InstancedMeshComponent)
