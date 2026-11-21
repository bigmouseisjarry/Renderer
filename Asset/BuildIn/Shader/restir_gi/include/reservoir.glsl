
void CleanGIReservoir(inout GIReservoir res)
{
	res.sampl.hitPos = vec3(0.0f);
	res.sampl.hitNormal = vec3(0.0f);
	res.sampl.outRadiance = vec3(0.0f);

	res.lum = 0.0f;
	res.sumWeights = 0.0f;
}

GIReservoir NewGIReservoir()
{
	GIReservoir result;
	CleanGIReservoir(result);
	result.numStreamSamples = 0;

	return result;
}

void RescaleGIReservoir(inout GIReservoir res, uint sampleNum)
{
	float scaleM = min(1.0f, float(sampleNum) / max(1u, res.numStreamSamples));
	res.numStreamSamples = min(res.numStreamSamples, sampleNum);
	res.sumWeights *= scaleM;
}

void UpdateGIReservoir(inout GIReservoir res, in HitSample hitSample, float lum, float proposalPdf, inout uvec4 bndState)
{
	res.numStreamSamples++;					

	// (1/4) * (3/(1/4)),缺少(1/4)
	float weight = lum / proposalPdf;												// 重要性重采样的权重，pdf/新分布下采样该点的概率

	res.sumWeights += weight;											// 更新总计权重
	if (SAMPLE < (weight / (res.sumWeights + 0.00001))) 		// 按Reservoir更新原则更新样本（蓝噪声掷硬币）
	{
		res.sampl = hitSample;
		res.lum = lum;
	}

	if(res.lum <= 0) CleanGIReservoir(res);

}

void UpdateGIReservoir(inout GIReservoir self, GIReservoir other, float lumScale, inout uvec4 bndState)
{
	self.numStreamSamples += other.numStreamSamples;

	float lum = lumScale * other.lum;
	float weight = lumScale * other.sumWeights;	

	self.sumWeights += weight;											// 更新总计权重
	if (SAMPLE < (weight / (self.sumWeights + 0.00001))) 		// 按Reservoir更新原则更新样本（蓝噪声掷硬币）
	{
		self.sampl = other.sampl;
		self.lum = lum;
	}

	if(self.lum <= 0) CleanGIReservoir(self);
}
