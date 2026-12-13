#version 450
layout(location=0) in vec2 a_pos; layout(location=1) in vec2 a_uv; layout(location=2) in vec4 a_col;
layout(push_constant) uniform PC { vec4 u[8]; } pc;
layout(location=0) out vec2 v_uv; layout(location=1) out vec4 v_col;
void main(){ vec4 p = vec4(a_pos,0.0,1.0);
  gl_Position = vec4(dot(pc.u[0],p), dot(pc.u[1],p), dot(pc.u[2],p), dot(pc.u[3],p)) + vec4(pc.u[5].xy,0.0,0.0);
  v_uv = a_uv; v_col = a_col * pc.u[4]; }
