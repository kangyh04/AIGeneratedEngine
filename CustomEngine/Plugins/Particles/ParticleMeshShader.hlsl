#include "ParticleDraw.hlsli"

// Matches c_particlesPerMeshGroup in ParticleSimulation.cpp.
static const uint c_particlesPerGroup = 64;
static const uint c_cornerCount = 4;
static const uint c_triangleCount = 2;

// In the order of Particles::SheetAnimation.
static const uint c_overLifetime = 1;
static const uint c_framesPerSecond = 2;

// The frame of the sheet of a particle of the age and the fraction of its life.
uint SheetFrame(ParticleSettings settings, float age, float lifeFraction)
{
	const uint frameCount = settings.sheetColumns * settings.sheetRows;
	if (settings.animation == c_overLifetime)
	{
		return min(uint(lifeFraction * frameCount), frameCount - 1);
	}
	if (settings.animation == c_framesPerSecond)
	{
		return uint(age * settings.framesPerSecond) % frameCount;
	}
	return 0;
}

// Each thread draws one particle of the ring, in the order of the sort list if there is one, as a quad along cameraRight and
// cameraUp. A dead particle gets a quad of no area.
[outputtopology("triangle")]
[numthreads(c_particlesPerGroup, 1, 1)]
void main(uint thread : SV_GroupThreadID, uint group : SV_GroupID, out vertices ParticleVertex outVertices[c_particlesPerGroup * c_cornerCount],
	out indices uint3 outTriangles[c_particlesPerGroup * c_triangleCount])
{
	StructuredBuffer<Particle> particles = ResourceDescriptorHeap[g_draw.particles];
	uint capacity = 0;
	uint stride = 0;
	particles.GetDimensions(capacity, stride);
	const uint first = group * c_particlesPerGroup;
	const uint count = min(c_particlesPerGroup, capacity - first);
	SetMeshOutputCounts(count * c_cornerCount, count * c_triangleCount);
	if (thread >= count)
	{
		return;
	}

	uint slot = first + thread;
	if (g_draw.sortList != c_unsorted)
	{
		StructuredBuffer<SortEntry> sortList = ResourceDescriptorHeap[g_draw.sortList];
		slot = sortList[slot].particle;
	}
	// Entries past the ring sort after every living particle, among the dead ones.
	Particle particle = (Particle)0;
	if (slot < capacity)
	{
		particle = particles[slot];
	}
	const bool alive = IsAlive(particle);
	const float lifeFraction = alive ? particle.age / particle.lifetime : 0.0f;
	const LifetimeSample sample = SampleLifetime(g_draw.lifetimeSamples, lifeFraction);
	const float size = alive ? sample.size : 0.0f;
	const ParticleSettings settings = GetSettings();
	const uint frame = SheetFrame(settings, particle.age, lifeFraction);
	Texture2DArray<float4> image = ResourceDescriptorHeap[g_draw.texture];
	uint3 imageSize;
	image.GetDimensions(imageSize.x, imageSize.y, imageSize.z);
	const bool frameInSlice = imageSize.z > 1;	// A sheet of one frame is the same either way.
	const float2 frameCorner = frameInSlice ? 0.0f : float2(frame % settings.sheetColumns, frame / settings.sheetColumns);
	const float2 frameSize = frameInSlice ? 1.0f : 1.0f / float2(settings.sheetColumns, settings.sheetRows);

	const uint firstVertex = thread * c_cornerCount;
	for (uint corner = 0; corner < c_cornerCount; corner++)
	{
		// x to the right and y down from 0 to 1, like the texture.
		const float2 quad = float2(corner & 1, corner >> 1);
		const float3 position = particle.position + (g_draw.cameraRight * (quad.x - 0.5f) + g_draw.cameraUp * (0.5f - quad.y)) * size;
		ParticleVertex vertex;
		vertex.pos = mul(float4(position, 1.0f), g_draw.viewProjection);
		vertex.uv = (frameCorner + quad) * frameSize;
		vertex.slice = frameInSlice ? frame : 0;
		vertex.color = sample.color;
		vertex.viewDepth = vertex.pos.w;
		outVertices[firstVertex + corner] = vertex;
	}
	outTriangles[thread * c_triangleCount] = uint3(firstVertex, firstVertex + 1, firstVertex + 2);
	outTriangles[thread * c_triangleCount + 1] = uint3(firstVertex + 2, firstVertex + 1, firstVertex + 3);
}
