// SPDX-License-Identifier: BSD-3-Clause
// A real two-view draw plus independent readback. No extension emulation.
(async () => {
  const report = {};
  const gl = document.createElement('canvas').getContext('webgl2',
    {xrCompatible:true, antialias:false});
  if (gl) try {
    const debug = gl.getExtension('WEBGL_debug_renderer_info');
    report.renderer = debug ? gl.getParameter(debug.UNMASKED_RENDERER_WEBGL) : gl.getParameter(gl.RENDERER);
    report.glExtensions = gl.getSupportedExtensions().filter(s => /multiview/i.test(s));
    const ext = gl.getExtension('OVR_multiview2') || gl.getExtension('OCULUS_multiview');
    if (ext) {
      report.views = gl.getParameter(ext.MAX_VIEWS_OVR);
      const target = gl.TEXTURE_2D_ARRAY;
      const texture = gl.createTexture();
      gl.bindTexture(target, texture);
      gl.texStorage3D(target, 1, gl.RGBA8, 4,4,2);
      const fb = gl.createFramebuffer();
      gl.bindFramebuffer(gl.FRAMEBUFFER, fb);
      ext.framebufferTextureMultiviewOVR(gl.FRAMEBUFFER, gl.COLOR_ATTACHMENT0, texture, 0,0,2);
      function check() {
        if (gl.checkFramebufferStatus(gl.FRAMEBUFFER) !== gl.FRAMEBUFFER_COMPLETE) throw Error('incomplete framebuffer');
      }
      check();
      const program = gl.createProgram();
      function compile(stage, source) {
        const shader = gl.createShader(stage);
        gl.shaderSource(shader, '#version 300 es\n#extension GL_OVR_multiview2 : require\n' + source);
        gl.compileShader(shader);
        if (!gl.getShaderParameter(shader,gl.COMPILE_STATUS)) throw Error(gl.getShaderInfoLog(shader));
        gl.attachShader(program, shader);
      }
      compile(gl.VERTEX_SHADER, `
        layout(num_views=2) in;
        flat out highp uint eye;
        void main(){
          eye = gl_ViewID_OVR;
          gl_Position = vec4(gl_VertexID==1?3.:-1.,gl_VertexID==2?3.:-1.,0.,1.);
        }`);
      compile(gl.FRAGMENT_SHADER, `
        precision highp float;
        flat in highp uint eye;
        out vec4 color;
        void main(){color=eye==0u?vec4(1,0,0,1):vec4(0,1,0,1);}`);
      gl.linkProgram(program);
      if (!gl.getProgramParameter(program,gl.LINK_STATUS)) throw Error(gl.getProgramInfoLog(program));
      gl.useProgram(program);
      gl.viewport(0,0,4,4);
      gl.clearColor(0,0,1,1);
      gl.clear(gl.COLOR_BUFFER_BIT);
      gl.drawArrays(gl.TRIANGLES,0,3);
      gl.bindFramebuffer(gl.FRAMEBUFFER,gl.createFramebuffer());
      report.eyes = [0,1].map(i => {
        gl.framebufferTextureLayer(gl.FRAMEBUFFER,gl.COLOR_ATTACHMENT0,texture,0,i);
        check();
        const pixels = new Uint8Array(4);
        gl.readPixels(2,2,1,1,gl.RGBA,gl.UNSIGNED_BYTE,pixels);
        return [...pixels];
      });
      report.error = gl.getError();
      report.passed = !gl.isContextLost() && !report.error &&
        report.eyes.join() === '255,0,0,255,0,255,0,255';
    }
  } catch(e){ report.glError = String(e); }
  finally { gl.getExtension('WEBGL_lose_context')?.loseContext(); }
  else report.glError='No XR-compatible WebGL2 context';
  if (navigator.gpu) try {
    const adapter = await navigator.gpu.requestAdapter({xrCompatible:true});
    if (adapter) {
      report.gpu = [adapter.info?.vendor, adapter.info?.architecture, adapter.info?.description];
      report.gpuFeatures = [...adapter.features].filter(s=>/instanc|view|multisampled-array/.test(s));
      report.gpuMaxViews = adapter.limits.maxViewInstanceCount ?? null;
    } else report.gpuError='No XR-compatible adapter';
  } catch(e) {report.gpuError=String(e);}
  else report.gpuError='No WebGPU';
  return report;
})()
