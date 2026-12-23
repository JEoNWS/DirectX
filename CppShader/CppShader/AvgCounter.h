#pragma once

struct AvgCounter
{
    static const int kWindow = 300;  // 몇 개를 모아 평균 낼지
    double sum    = 0.0;             // 지금까지 더한 합
    int    count  = 0;               // 지금까지 더한 개수
    float  result = 0.0f;            // 마지막으로 완성된 평균 (화면에 표시할 값)

    void Add(float value)
    {
        sum += value;
        count++;
        
        if (count >= kWindow)
        {
            result = sum / count;
            sum = 0.0;
            count = 0;
        }
    }
    
    void Reset()
    {
        sum = 0.0;
        count = 0;
        result = 0.0f;
    }
};