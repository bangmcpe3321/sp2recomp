#version 450
layout(set=0,binding=0) uniform sampler2D reflection_layer;
layout(set=0,binding=1) uniform sampler2D raster_depth;
layout(set=0,binding=2,std140) uniform Camera {
    vec4 eye_distance;vec4 view[3];vec4 projection[4];vec4 crop;vec4 controls;
} camera;
layout(push_constant) uniform Composite {vec4 parameters;} composite;
layout(location=0) out vec4 color;
void main(){
    ivec2 pixel=ivec2(gl_FragCoord.xy);
    vec2 uv=gl_FragCoord.xy/composite.parameters.xy;
    vec3 view_ray=vec3((uv.x*2-1)/camera.projection[0].x,(1-uv.y*2)/camera.projection[1].y,-1);
    vec3 ray=vec3(camera.view[0].x*view_ray.x+camera.view[1].x*view_ray.y+camera.view[2].x*view_ray.z,
                  camera.view[0].y*view_ray.x+camera.view[1].y*view_ray.y+camera.view[2].y*view_ray.z,
                  camera.view[0].z*view_ray.x+camera.view[1].z*view_ray.y+camera.view[2].z*view_ray.z);
    if(abs(ray.y)<1e-8)discard;
    // Reconstruct color with bilinear weights, but validate each floor height
    // separately. Filtering the alpha/height channel would blend empty samples
    // and different floor levels into nonexistent surfaces.
    ivec2 layer_size=textureSize(reflection_layer,0);
    vec2 location=uv*vec2(layer_size)-0.5;
    ivec2 first=ivec2(floor(location));vec2 fraction=fract(location);
    float depth=texelFetch(raster_depth,pixel,0).r;
    if(depth<=0||depth>=1||isnan(depth)||isinf(depth))discard;
    float denominator=depth*2-1+camera.projection[2].z;
    if(abs(denominator)<1e-8||abs(camera.projection[2].w)<1e-8)discard;
    float view_distance=camera.projection[2].w/denominator;
    float actual_height=camera.eye_distance.y+ray.y*view_distance;
    // Allow D32/projection rounding at distance, but reject distinct nearby
    // surfaces even when their normalized depths differ by less than the bias.
    float height_tolerance=0.05+abs(ray.y)*2*view_distance*view_distance*2.5e-7/abs(camera.projection[2].w);
    vec4 samples[4];float weights[4];float anchor_height=0,anchor_error=1e30,anchor_weight=-1;
    for(int y=0;y<2;++y)for(int x=0;x<2;++x){
        int i=y*2+x;weights[i]=0;samples[i]=vec4(0);
        float weight=(x==0?1-fraction.x:fraction.x)*(y==0?1-fraction.y:fraction.y);
        if(weight<=0)continue;
        ivec2 at=clamp(first+ivec2(x,y),ivec2(0),layer_size-1);
        vec4 reflected=texelFetch(reflection_layer,at,0);
        if(isnan(reflected.a)||isinf(reflected.a)||abs(reflected.a)>1e6)continue;
        float height_error=abs(reflected.a-actual_height);
        if(height_error>height_tolerance)continue;
        float t=(reflected.a-camera.eye_distance.y)/ray.y;
        if(t<=0)continue;
        vec4 world=vec4(camera.eye_distance.xyz+ray*t,1);
        float z=dot(camera.view[2],world);
        float predicted=(camera.projection[2].z*z+camera.projection[2].w)/-z*0.5+0.5;
        if(predicted<0||predicted>1||abs(depth-predicted)>composite.parameters.w)continue;
        samples[i]=reflected;weights[i]=weight;
        if(height_error<anchor_error||(height_error==anchor_error&&weight>anchor_weight)){
            anchor_height=reflected.a;anchor_error=height_error;anchor_weight=weight;
        }
    }
    vec3 radiance=vec3(0);float coverage=0;
    for(int i=0;i<4;++i)if(weights[i]>0&&abs(samples[i].a-anchor_height)<=0.05){
        radiance+=samples[i].rgb*weights[i];coverage+=weights[i];
    }
    if(coverage<=1e-6)discard;
    // Missing/depth-rejected neighbors reduce opacity rather than stretching
    // the surviving sample across the boundary. The scene itself stays sharp.
    color=vec4(radiance/coverage,composite.parameters.z*coverage);
}
